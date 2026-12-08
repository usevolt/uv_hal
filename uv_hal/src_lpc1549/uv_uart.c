/* 
 * This file is part of the uv_hal distribution (www.usevolt.fi).
 * Copyright (c) 2017 Usevolt Oy.
 * 
 *
 * MIT License
 *
 * Copyright (c) 2019 usevolt
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "uv_uart.h"


#if CONFIG_UART

#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include "uv_gpio.h"
#include "chip.h"
#include "uart_15xx.h"
#include "swm_15xx.h"
#include "iocon_15xx.h"
#include "uv_memory.h"
#include "uv_utilities.h"
#if CONFIG_RTOS
#include "uv_rtos.h"
#endif





typedef struct {
	void (*callback[UART_COUNT])(void*, uv_uarts_e);
	uv_streambuffer_st rx_buffer[UART_COUNT];
	uv_streambuffer_st tx_buffer[UART_COUNT];
	// false makes the transmitter ignore the CTS input, see
	// uv_uart_set_cts_enabled()
	bool cts_enabled[UART_COUNT];
	// see uv_uart_get_rx_lost()
	uint32_t rx_overruns[UART_COUNT];
	uint32_t rx_drops[UART_COUNT];
} uart_st;


static uart_st _this = {
		.cts_enabled = { true, true, true }
};

#define this (&_this)


// RTS is raised ("stop sending") when fewer than this many bytes are free in
// the RX ring. The USART has no RX FIFO, so this only has to cover the byte
// or two the peer still has in flight when it sees RTS.
#define UART_RTS_HIGH_WATER			8


#if CONFIG_UART0 && CONFIG_UART0_RX_DMA
// UART0 RX FIFO, filled by the DMA: the USART has none of its own, so a byte
// has to be fetched before the next one is complete, 11 us at 921600. No
// interrupt keeps to that with a CAN interrupt of the same priority around.
// The DMA does, whatever the CPU is doing.
//
// The FIFO is two blocks the DMA fills in turn for ever, with an interrupt
// after each. The channel's XFERCFG register alone tells where it is: the
// transfers left of the block, and which of the blocks, from its interrupt
// flag (SETINTA the first, SETINTB the second).
#define RX_DMA_FIFO_LEN				(sizeof(rx_dma.fifo))
#define RX_DMA_BLOCK_LEN			(RX_DMA_FIFO_LEN / 2u)
// The fill level is checked at every block at the latest. RTS is raised when
// the FIFO might not take one more block and what comes before the interrupt
// is served and the peer has stopped, and lowered at half of that.
#define RX_DMA_RTS_MARGIN			32u
#define RX_DMA_RTS_HIGH				(RX_DMA_BLOCK_LEN - RX_DMA_RTS_MARGIN)
#define RX_DMA_RTS_LOW				(RX_DMA_RTS_HIGH / 2u)

static struct {
	// The DMA's channel table, which has to be at a multiple of 512. Channel
	// 0, USART0 RX, is the only one in use, so the rest of the table's room
	// holds the block descriptors and the FIFO itself.
	DMA_CHDESC_T channel;
	DMA_CHDESC_T block[2];
	// a power of two, as the byte counters below wrap around
	uint8_t fifo[256];
} rx_dma __attribute__((aligned(512)));
// blocks filled, and bytes read, since power-on
static volatile uint32_t rx_dma_blocks;
static uint32_t rx_dma_tail;


static void rx_dma_init(void) {
	for (uint32_t i = 0; i < 2u; i++) {
		rx_dma.block[i].xfercfg = DMA_XFERCFG_CFGVALID | DMA_XFERCFG_RELOAD |
				DMA_XFERCFG_SWTRIG | DMA_XFERCFG_WIDTH_8 |
				DMA_XFERCFG_SRCINC_0 | DMA_XFERCFG_DSTINC_1 |
				DMA_XFERCFG_XFERCOUNT(RX_DMA_BLOCK_LEN) |
				((i == 0u) ? DMA_XFERCFG_SETINTA : DMA_XFERCFG_SETINTB);
		rx_dma.block[i].source = (uint32_t) &LPC_USART0->RXDATA;
		// the address of the last byte
		rx_dma.block[i].dest = (uint32_t)
				&rx_dma.fifo[(i + 1u) * RX_DMA_BLOCK_LEN - 1u];
		rx_dma.block[i].next = (uint32_t) &rx_dma.block[1u - i];
	}
	rx_dma.channel = rx_dma.block[0];
	rx_dma_blocks = 0;
	rx_dma_tail = 0;

	Chip_DMA_Init(LPC_DMA);
	Chip_DMA_SetSRAMBase(LPC_DMA, (uint32_t) &rx_dma);
	Chip_DMA_Enable(LPC_DMA);
	LPC_DMA->DMACH[DMAREQ_USART0_RX].CFG = DMA_CFG_PERIPHREQEN;
	Chip_DMA_EnableIntChannel(LPC_DMA, DMAREQ_USART0_RX);
	Chip_DMA_EnableChannel(LPC_DMA, DMAREQ_USART0_RX);
	LPC_DMA->DMACH[DMAREQ_USART0_RX].XFERCFG = rx_dma.block[0].xfercfg;
	NVIC_SetPriority(DMA_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY);
	NVIC_EnableIRQ(DMA_IRQn);
}


/// @brief: Bytes received since power-on. With the DMA interrupt masked.
static uint32_t rx_dma_head(void) {
	uint32_t cfg = LPC_DMA->DMACH[DMAREQ_USART0_RX].XFERCFG;
	uint32_t block = (cfg & DMA_XFERCFG_SETINTB) ? 1u : 0u;
	// the register has the transfers left - 1, all ones for none
	uint32_t left = (((cfg >> 16) & 0x3FFu) + 1u) & 0x3FFu;
	uint32_t blocks = rx_dma_blocks;
	if ((blocks & 1u) != block) {
		// a block was finished, but its interrupt not served yet
		blocks++;
	}
	else {
	}
	return blocks * RX_DMA_BLOCK_LEN + (RX_DMA_BLOCK_LEN - left);
}


/// @brief: Bytes in the FIFO, RTS driven accordingly. With the DMA interrupt
/// masked.
static uint32_t rx_dma_update(void) {
	uint32_t head = rx_dma_head();
	uint32_t used = head - rx_dma_tail;
	if (used > RX_DMA_FIFO_LEN) {
		// the peer did not stop: what is in the FIFO is a mix of new and old
		this->rx_drops[0] += used;
		rx_dma_tail = head;
		used = 0;
	}
	else {
	}
#if CONFIG_UART0_RTS_IO
	if (used > RX_DMA_RTS_HIGH) {
		uv_gpio_set(CONFIG_UART0_RTS_IO, true);
	}
	else if (used < RX_DMA_RTS_LOW) {
		uv_gpio_set(CONFIG_UART0_RTS_IO, false);
	}
	else {
	}
#endif
	return used;
}


void DMA_IRQHandler(void) {
	// one flag per block: both are up if an interrupt was held off for long
	if (Chip_DMA_GetActiveIntAChannels(LPC_DMA) & (1u << DMAREQ_USART0_RX)) {
		Chip_DMA_ClearActiveIntAChannel(LPC_DMA, DMAREQ_USART0_RX);
		rx_dma_blocks++;
	}
	else {
	}
	if (Chip_DMA_GetActiveIntBChannels(LPC_DMA) & (1u << DMAREQ_USART0_RX)) {
		Chip_DMA_ClearActiveIntBChannel(LPC_DMA, DMAREQ_USART0_RX);
		rx_dma_blocks++;
	}
	else {
	}
	(void) rx_dma_update();
}


/// @brief: Reads up to *max_len* bytes, waiting for the first one
static int32_t rx_dma_get(char *dest, uint32_t max_len, int wait_ms) {
	uint32_t len = 0;
	int32_t wait = wait_ms;
	bool done = false;
	while (!done) {
		uv_enter_critical();
		uint32_t used = rx_dma_update();
		while ((len < max_len) && (len < used)) {
			dest[len] = (char) rx_dma.fifo[rx_dma_tail % RX_DMA_FIFO_LEN];
			rx_dma_tail++;
			len++;
		}
		(void) rx_dma_update();
		uv_exit_critical();
		if ((len > 0u) || (wait <= 0)) {
			done = true;
		}
		else {
			uv_rtos_task_delay(1);
			wait--;
		}
	}
	return (int32_t) len;
}
#endif


static uint8_t get_i(uv_uarts_e uart);
static inline bool cts(uv_uarts_e uart);


/// @brief: Drives RTS from the RX ring fill level. Called with the UART
/// interrupt masked (ISR or critical section) so that the level read and
/// the pin written cannot be overtaken by a byte the ISR pushes in between.
static inline void update_rts(uv_uarts_e uart) {
#if CONFIG_UART0 && CONFIG_UART0_RX_DMA
	// UART0 RTS is driven from the DMA FIFO, see rx_dma_update()
#elif CONFIG_UART0 && CONFIG_UART0_RTS_IO
	if (uart == UART0) {
		uv_gpio_set(CONFIG_UART0_RTS_IO,
					uv_streambuffer_get_free_space(&this->rx_buffer[0]) <
					UART_RTS_HIGH_WATER);
	}
#endif
#if CONFIG_UART1 && CONFIG_UART1_RTS_IO
	if (uart == UART1) {
		uv_gpio_set(CONFIG_UART1_RTS_IO,
					uv_streambuffer_get_free_space(&this->rx_buffer[1]) <
					UART_RTS_HIGH_WATER);
	}
#endif
#if CONFIG_UART2 && CONFIG_UART2_RTS_IO
	if (uart == UART2) {
		uv_gpio_set(CONFIG_UART2_RTS_IO,
					uv_streambuffer_get_free_space(&this->rx_buffer[2]) <
					UART_RTS_HIGH_WATER);
	}
#endif
	(void) uart;
}


//UART interrupt handlers
#if CONFIG_UART0
void UART0_IRQHandler(void) {
	char c;
	// The USART has no rx FIFO: a byte not fetched before the next one is
	// complete is lost, and the hardware flags it
	if (Chip_UART_GetStatus(LPC_USART0) & UART_STAT_OVERRUNINT) {
		Chip_UART_ClearStatus(LPC_USART0, UART_STAT_OVERRUNINT);
		this->rx_overruns[0]++;
	}
	else {
	}
#if !CONFIG_UART0_RX_DMA
	if (Chip_UART_GetIntStatus(LPC_USART0) & UART_INTEN_RXRDY) {
		if (Chip_UART_Read(LPC_USART0, &c, 1)) {
			if (uv_streambuffer_push_isr(&this->rx_buffer[0], &c, 1) == 0) {
				this->rx_drops[0]++;
			}
			else {
			}
			update_rts(UART0);
			if (this->callback[0]) {
				this->callback[0](__uv_get_user_ptr(), (uv_uarts_e) LPC_USART0);
			}
		}
	}
	else
#endif
	{
		// UART_INTEN_TXRDY
	   if (Chip_UART_GetStatus(LPC_USART0) & UART_STAT_TXRDY) {
		   // CTS is checked before every byte, not only when a transmission
		   // is started. Held back by CTS, the hal step restarts it.
		   if (cts(UART0) &&
				   uv_streambuffer_pop_isr(&this->tx_buffer[0], &c, 1)) {
				Chip_UART_SendByte(LPC_USART0, c);
		   }
		   else {
			   Chip_UART_IntDisable(LPC_USART0, UART_INTEN_TXRDY);
		   }
	   }
	}
}
#endif
#if CONFIG_UART1
void UART1_IRQHandler(void) {
}
#endif
#if CONFIG_UART2
void UART2_IRQHandler(void) {
}
#endif




static uint8_t get_i(uv_uarts_e uart) {
	uint8_t i = 0;
	(void) uart;
#if CONFIG_UART1
	if (uart == UART1) {
		i = 1;
	}
#endif
#if CONFIG_UART2
	if (uart == UART2) {
		i = 2;
	}
#endif
	return i;
}


void uv_uart_add_callback(uv_uarts_e uart,
		void (*callback_function)(void* user_ptr, uv_uarts_e uart)) {
#if CONFIG_UART0
	if (uart == UART0) { uart = 0; }

#endif
#if CONFIG_UART1
	if (uart == UART1) { uart = 1; }
#endif
#if CONFIG_UART2
	if (uart == UART2) { uart = 2; }
#endif
	this->callback[uart] = callback_function;
}


static inline bool cts(uv_uarts_e uart) {
	bool ret = true;
	uv_gpios_e cts = 0;
#if CONFIG_UART0_CTS_IO
	if (uart == UART0) {
		cts = CONFIG_UART0_CTS_IO;
	}
#endif
#if CONFIG_UART1_CTS_IO
	if (uart == UART1) {
		cts = CONFIG_UART1_CTS_IO;
	}
#endif
#if CONFIG_UART2_CTS_IO
	if (uart == UART2) {
		cts = CONFIG_UART2_CTS_IO;
	}
#endif
#if CONFIG_UART3_CTS_IO
	if (uart == UART3) {
		cts = CONFIG_UART3_CTS_IO;
	}
#endif
	if (cts && this->cts_enabled[get_i(uart)]) {
		ret = !uv_gpio_get(cts);
	}
	return ret;
}



uv_errors_e _uv_uart_init(uv_uarts_e uart) {
	uv_errors_e ret = ERR_NONE;

	// common USART baudrates are multiples of 115200. Currently highest used
	// baudrate is 921600,thus set USART clock to multiples of that
	Chip_Clock_SetUARTBaseClockRate(115200 * 8 * 16, true);

	#if CONFIG_UART0
	uint32_t baud;
	if (uart == UART0) {
		baud = CONFIG_UART0_BAUDRATE;
#if !CONFIG_UART0_RX_DMA
		if (uv_streambuffer_init(&this->rx_buffer[0],
				CONFIG_UART0_RX_BUFFER_SIZE) != ERR_NONE) {
			printf("UART: Not enough RAM for rx buffer\n");
		}
#endif
		if (uv_streambuffer_init(&this->tx_buffer[0],
				CONFIG_UART0_TX_BUFFER_SIZE) != ERR_NONE) {
			printf("UART: Not enough RAM for TX buffer\n");
		}
		Chip_IOCON_PinMuxSet(LPC_IOCON, uv_gpio_get_port(CONFIG_UART0_TX_PIN),
				uv_gpio_get_pin(CONFIG_UART0_TX_PIN),
				(IOCON_FUNC0 | IOCON_MODE_INACT | IOCON_DIGMODE_EN));
		Chip_IOCON_PinMuxSet(LPC_IOCON, uv_gpio_get_port(CONFIG_UART0_RX_PIN),
				uv_gpio_get_pin(CONFIG_UART0_RX_PIN),
				(IOCON_FUNC0 | IOCON_MODE_INACT | IOCON_DIGMODE_EN));

		Chip_SWM_MovablePortPinAssign(SWM_UART0_TXD_O,
				uv_gpio_get_port(CONFIG_UART0_TX_PIN),
				uv_gpio_get_pin(CONFIG_UART0_TX_PIN));
		Chip_SWM_MovablePortPinAssign(SWM_UART0_RXD_I,
				uv_gpio_get_port(CONFIG_UART0_RX_PIN),
				uv_gpio_get_pin(CONFIG_UART0_RX_PIN));
#if CONFIG_UART0_CTS_IO
		uv_gpio_init_input(CONFIG_UART0_CTS_IO, PULL_DOWN_ENABLED);
#endif
#if CONFIG_UART0_RTS_IO
		// RTS low: there is room in the rx buffer
		uv_gpio_init_output(CONFIG_UART0_RTS_IO, false);
#endif
		NVIC_SetPriority(UART0_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY);
		NVIC_EnableIRQ(UART0_IRQn);

	}
#endif
#if CONFIG_UART1
	if (uart == UART1) {
		baud = CONFIG_UART1_BAUDRATE;
		uv_ring_buffer_init(&this->buffer[1], uart1_rxbuffer, CONFIG_UART1_RX_BUFFER_SIZE, sizeof(char));
		Chip_IOCON_PinMuxSet(LPC_IOCON, uv_gpio_port(CONFIG_UART1_TX_PIN),
				uv_gpio_pin(CONFIG_UART1_TX_PIN), (IOCON_FUNC0 | IOCON_MODE_INACT | IOCON_DIGMODE_EN));
		Chip_IOCON_PinMuxSet(LPC_IOCON, uv_gpio_port(CONFIG_UART1_RX_PIN),
				uv_gpio_pin(CONFIG_UART1_RX_PIN), (IOCON_FUNC0 | IOCON_MODE_INACT | IOCON_DIGMODE_EN));

		Chip_SWM_MovablePortPinAssign(SWM_UART1_TXD_O,
				uv_gpio_port(CONFIG_UART1_TX_PIN), uv_gpio_pin(CONFIG_UART1_TX_PIN));
		Chip_SWM_MovablePortPinAssign(SWM_UART1_RXD_I,
				uv_gpio_port(CONFIG_UART1_RX_PIN), uv_gpio_pin(CONFIG_UART1_RX_PIN));
		NVIC_EnableIRQ(UART1_IRQn);
	}
#endif
#if CONFIG_UART2
	if (uart == UART2) {
		baud = CONFIG_UART2_BAUDRATE;
		uv_ring_buffer_init(&this->buffer[2], uart2_rxbuffer, CONFIG_UART2_RX_BUFFER_SIZE, sizeof(char));
		Chip_IOCON_PinMuxSet(LPC_IOCON, uv_gpio_port(CONFIG_UART2_TX_PIN),
				uv_gpio_pin(CONFIG_UART2_TX_PIN), (IOCON_FUNC0 | IOCON_MODE_INACT | IOCON_DIGMODE_EN));
		Chip_IOCON_PinMuxSet(LPC_IOCON, uv_gpio_port(CONFIG_UART2_RX_PIN),
				uv_gpio_pin(CONFIG_UART2_RX_PIN), (IOCON_FUNC0 | IOCON_MODE_INACT | IOCON_DIGMODE_EN));

		Chip_SWM_MovablePortPinAssign(SWM_UART2_TXD_O,
				uv_gpio_port(CONFIG_UART2_TX_PIN), uv_gpio_pin(CONFIG_UART2_TX_PIN));
		Chip_SWM_MovablePortPinAssign(SWM_UART2_RXD_I,
				uv_gpio_port(CONFIG_UART2_RX_PIN), uv_gpio_pin(CONFIG_UART2_RX_PIN));
		NVIC_EnableIRQ(UART2_IRQn);
	}
#endif
	this->callback[0] = NULL;
	this->callback[1] = NULL;
	this->callback[2] = NULL;

	Chip_UART_Init((void*) uart);
	Chip_UART_ConfigData((void*) uart,
			UART_CFG_PARITY_NONE | UART_CFG_STOPLEN_1 | UART_CFG_DATALEN_8);
	Chip_UART_SetBaud((void*) uart, baud);
	Chip_UART_TXEnable((void*) uart);
#if CONFIG_UART0 && CONFIG_UART0_RX_DMA
	if (uart == UART0) {
		rx_dma_init();
	}
	else
#endif
	{
		Chip_UART_IntEnable((void*) uart, UART_INTEN_RXRDY);
	}

	Chip_UART_Enable((void*) uart);

	return ret;
}





uv_errors_e uv_uart_send_char(uv_uarts_e uart, char buffer) {
	uv_errors_e ret = ERR_NONE;

	// sent from the hal step, like uv_uart_send_str() always did
	uv_streambuffer_push(&this->tx_buffer[get_i(uart)], &buffer, 1, 0);

	return ret;
}


void send_next_byte(uv_uarts_e uart) {
	uint8_t i = get_i(uart);
	if (cts(uart) &&
			(Chip_UART_GetStatus((void*) uart) & UART_STAT_TXRDY)) {
		char c;
		if (uv_streambuffer_pop(&this->tx_buffer[i], &c, 1, 0)) {
			Chip_UART_SendByte((void*) uart, c);
			Chip_UART_IntEnable((void*) uart, UART_INTEN_TXRDY);
		}
	}
}


int32_t uv_uart_send(uv_uarts_e uart, char *buffer, uint32_t length) {
	uint8_t i = get_i(uart);
	int32_t len = 0;

	if (length) {
		// Not the _isr variants: from a task those discard the saved mask
		// and unmask everything on exit, even inside an outer critical
		// section.
		uv_enter_critical();
		// Note: When calling FreeRTOS API functions from critical sections,
		// wait_ms has to be 0!
		len = uv_streambuffer_push(&this->tx_buffer[i], buffer, length, 0);
		send_next_byte(uart);
		uv_exit_critical();
	}


	return len;
}



uv_errors_e uv_uart_send_str(uv_uarts_e uart, char *buffer) {
	while (*buffer != '\0') {
		uv_uart_send_char(uart, *buffer);

		buffer++;
	}

	return ERR_NONE;
}


int32_t uv_uart_get_tx_free_space(uv_uarts_e uart) {
	uint8_t i = get_i(uart);

	return uv_streambuffer_get_free_space(&this->tx_buffer[i]);
}


int32_t uv_uart_get(uv_uarts_e uart, char *dest, uint32_t max_len, int wait_ms) {
	int32_t ret = 0;

	uint32_t i = 0;
#if CONFIG_UART0
	if (uart == UART0) { i = 0; }
#endif
#if CONFIG_UART1
	if (uart == UART1) { i = 1; }
#endif
#if CONFIG_UART2
	if (uart == UART2) { i = 2; }
#endif

#if CONFIG_UART0 && CONFIG_UART0_RX_DMA
	if (uart == UART0) {
		ret = rx_dma_get(dest, max_len, wait_ms);
	}
	else
#endif
	{
		ret = uv_streambuffer_pop(&this->rx_buffer[i], dest, max_len, wait_ms);
		uv_enter_critical();
		update_rts(uart);
		uv_exit_critical();
	}

	return ret;
}



bool uv_uart_receive_cmp(uv_uarts_e uart, char *str, uint32_t max_len, int wait_ms) {
	bool ret = false;
	int32_t i = 0;
	char c;
	while (uv_uart_get(uart, &c, 1, wait_ms)) {
		if (c == str[i]) {
			i++;
			if (i == max_len) {
				ret = true;
				break;
			}
		}
		else {
			break;
		}
	}
	return ret;
}


void uv_uart_clear_rx_buffer(uv_uarts_e uart) {
	uint32_t i = uart;
#if CONFIG_UART0
	if (uart == UART0) { i = 0; }
#endif
#if CONFIG_UART1
	if (uart == UART1) { i = 1; }
#endif
#if CONFIG_UART2
	if (uart == UART2) { i = 2; }
#endif
#if CONFIG_UART0 && CONFIG_UART0_RX_DMA
	if (uart == UART0) {
		uv_enter_critical();
		rx_dma_tail = rx_dma_head();
		(void) rx_dma_update();
		uv_exit_critical();
	}
	else
#endif
	{
		uv_streambuffer_clear(&this->rx_buffer[i]);
		uv_enter_critical();
		update_rts(uart);
		uv_exit_critical();
	}
}


void uv_uart_get_rx_lost(uv_uarts_e uart, uint32_t *overruns, uint32_t *drops) {
	uint8_t i = get_i(uart);
	if (overruns != NULL) {
		*overruns = this->rx_overruns[i];
	}
	else {
	}
	if (drops != NULL) {
		*drops = this->rx_drops[i];
	}
	else {
	}
}


void uv_uart_set_cts_enabled(uv_uarts_e uart, bool value) {
	uv_enter_critical();
	this->cts_enabled[get_i(uart)] = value;
	// restart a transmission that CTS had stalled
	send_next_byte(uart);
	uv_exit_critical();
}



void uv_uart_break_start(uv_uarts_e uart) {
	((LPC_USART_T*) uart)->CTRL |= UART_CTRL_TXBRKEN;
}

void uv_uart_break_stop(uv_uarts_e uart) {
	((LPC_USART_T*) uart)->CTRL &= ~UART_CTRL_TXBRKEN;
}


void _uv_uart_hal_step(uint16_t step_ms) {
#if CONFIG_UART0
	uv_enter_critical();
	send_next_byte(UART0);
	uv_exit_critical();
#endif
#if CONFIG_UART1
	uv_enter_critical();
	send_next_byte(UART1);
	uv_exit_critical();
#endif
#if CONFIG_UART2
	uv_enter_critical();
	send_next_byte(UART2);
	uv_exit_critical();
#endif
#if CONFIG_UART3
	uv_enter_critical();
	send_next_byte(UART3);
	uv_exit_critical();
#endif
}

#endif
