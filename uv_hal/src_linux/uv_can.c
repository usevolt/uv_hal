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

#include "uv_can.h"

#if CONFIG_CAN

#if CONFIG_CANOPEN
#include "uv_canopen.h"
#endif

#include "uv_gpio.h"
#include "uv_utilities.h"
#include "uv_rtos.h"
#if CONFIG_TERMINAL_CAN
#include "uv_terminal.h"
#include "uv_memory.h"
#include "uv_uart.h"
#endif
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <linux/can/error.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#ifndef _GNU_SOURCE
#define _GNU_SOURCE     /* To get defns of NI_MAXSERV and NI_MAXHOST */
#endif
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netdb.h>
#include <ifaddrs.h>
#include <stdlib.h>
#include <linux/if_link.h>


#if !defined(PRINT)
#define PRINT(...) printf(__VA_ARGS__)
#endif

#if CONFIG_CAN_LOG
extern bool can_log;
#endif

#define DEV_COUNT_MAX			30

typedef enum {
	CAN_STATE_INIT = 0,
	CAN_STATE_OPEN,
	CAN_STATE_FAULT
} can_state_e;

typedef struct {
	can_state_e state;
	unsigned int baudrate;
	// can dev socket
	int soc;
	char dev[32];
	uv_can_message_st rx_buffer_data[CONFIG_CAN0_RX_BUFFER_SIZE];
	uv_ring_buffer_st rx_buffer;
	uv_can_message_st tx_buffer_data[CONFIG_CAN0_TX_BUFFER_SIZE];
	uv_ring_buffer_st tx_buffer;
	struct timeval lastrxtime;

	// list of available CAN devices
	char devs[DEV_COUNT_MAX][32];
	// count of CAN devs
	int32_t dev_count;

	bool (*rx_callback)(void *user_ptr, uv_can_msg_st *msg);
	bool (*tx_callb)(void *user_ptr, uv_can_msg_st *msg, can_send_flags_e flags);

#if CONFIG_TERMINAL_CAN
	uv_ring_buffer_st char_buffer;
	char char_buffer_data[CONFIG_TERMINAL_BUFFER_SIZE];
#endif

} can_st;


static can_st _can = {
		.state = CAN_STATE_INIT,
		.baudrate = 250000,
		.dev = "can0",
		.dev_count = 0,
		.soc = -1,
		.rx_callback = NULL,
		.tx_callb = NULL
};
#define this (&_can)

// When true, the privileged "ip link" commands needed to bring the CAN netdev
// up are run through pkexec, which shows a native graphical password dialog,
// instead of sudo, which prompts on the controlling terminal. Enabled by the
// application when it runs with a graphical UI (see uv_can_use_gui_password()).
static bool can_gui_password = false;


void uv_can_use_gui_password(bool enable) {
	can_gui_password = enable;
}


void uv_can_set_rx_msg_callbacks(void (*config_callb)(uv_can_channels_e chn,
		unsigned int id,
		unsigned int mask,
		uv_can_msg_types_e type),
		void (*clear_callb)(uv_can_channels_e chn)) {

}


void _uv_can_hal_send(uv_can_channels_e chn);
static bool cclose(void);
static bool copen(void);
static bool ifname_valid(const char *name);

char *uv_can_get_device_name(int32_t i) {
	if (i < this->dev_count) {
		return this->devs[i];
	}
	else {
		return NULL;
	}
}

/// @brief: Returns the count of found CAN interface devices
int32_t uv_can_get_device_count(void) {
	return this->dev_count;
}


void uv_can_set_dev(uv_can_channels_e can_dev) {
	strcpy(this->dev, can_dev);
}


uv_can_channels_e uv_can_get_dev(void) {
	return (uv_can_channels_e) this->dev;
}


/// @brief: Reads the integer in /sys/class/net/<name>/<attr>. False when the
/// interface has no such attribute.
static bool sysfs_read_int(const char *name, const char *attr, long *dst) {
	bool ret = false;
	char path[128];
	snprintf(path, sizeof(path), "/sys/class/net/%s/%s", name, attr);
	FILE *f = fopen(path, "r");
	if (f != NULL) {
		ret = (fscanf(f, "%ld", dst) == 1);
		fclose(f);
	}
	return ret;
}


bool uv_can_device_is_can(const char *name) {
	bool ret;
	long type = 0;
	if (sysfs_read_int(name, "type", &type)) {
		// ARPHRD_CAN
		ret = (type == 280);
	}
	else {
		// no sysfs to ask: the name is all there is to go by
		ret = ((strncmp(name, "can", 3) == 0) ||
				(strncmp(name, "vcan", 4) == 0));
	}
	return ret;
}


bool uv_can_device_is_virtual(const char *name) {
	bool ret;
	char path[128];
	snprintf(path, sizeof(path), "/sys/class/net/%s", name);
	if (access(path, F_OK) == 0) {
		// a hardware interface has a "device" link to what it sits on
		snprintf(path, sizeof(path), "/sys/class/net/%s/device", name);
		ret = (access(path, F_OK) != 0);
	}
	else {
		ret = (strncmp(name, "vcan", 4) == 0);
	}
	return ret;
}



/// @brief: Opens a socket to a SocketCAN device
static bool copen(void) {
	bool ret = true;
	struct ifreq ifr;
	struct sockaddr_can addr;

	if (this->state != CAN_STATE_OPEN) {
		cclose();
	}

	/* open socket. SOCK_CLOEXEC so the socket is released automatically if the
	 * application re-executes itself (uv_app_restart), instead of leaking into
	 * the new process image. */
	this->soc = socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC, CAN_RAW);
	if(this->soc < 0) {
		PRINT("Opening the socket failed with error code %i\n", this->soc);
		ret = false;
	}
	else {
		addr.can_family = AF_CAN;
		strcpy(ifr.ifr_name, this->dev);

		if (ioctl(this->soc, SIOCGIFINDEX, &ifr) < 0) {
			PRINT("ioctl failed, CAN bus not available.\n");
			ret = false;
		}
		else {
			addr.can_ifindex = ifr.ifr_ifindex;

			if (bind(this->soc, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
				PRINT("Binding to the CAN socket failed\n");
				ret = false;
			}
			else {
				can_err_mask_t err_mask = ( CAN_ERR_MASK );
				setsockopt(this->soc, SOL_CAN_RAW, CAN_RAW_ERR_FILTER,
						&err_mask, sizeof(err_mask));


				PRINT("CAN socket opened to device %s, fd: %i\n",
						this->dev, this->soc);
				this->state = CAN_STATE_OPEN;
			}
		}
	}

	return ret;
}


/// @brief: Closes the socket to the SocketCAN device
static bool cclose(void) {
	bool ret = true;

	if (this->state == CAN_STATE_OPEN) {
		close(this->soc);
		PRINT("Socket closed.\n");
	}

	this->state = CAN_STATE_INIT;
	return ret;
}

void uv_can_close(void) {
	cclose();
}

uv_errors_e uv_can_add_tx_callback(uv_can_channels_e channel,
		bool (*callback_function)(void *user_ptr, uv_can_msg_st *msg,
				can_send_flags_e flags)) {
	this->tx_callb = callback_function;

	return ERR_NONE;
}


#if CONFIG_TARGET_LINUX

/// @brief: Runs shell command *command* and reads its first line of output into
/// *dest* (a buffer of *dest_len* bytes). Returns true if a line was read.
///
/// fgets is retried on EINTR: when this runs under the FreeRTOS POSIX scheduler,
/// the periodic tick is delivered as a signal that interrupts the blocking read,
/// making a plain fgets return NULL (errno == EINTR) even though the command
/// produced output. Without the retry the caller would misread the netdev state.
static bool popen_read_line(const char *command, char *dest, size_t dest_len) {
	bool ret = false;
	FILE *fp = popen(command, "r");
	if (fp != NULL) {
		char *line;
		do {
			errno = 0;
			line = fgets(dest, dest_len, fp);
		} while (line == NULL && ferror(fp) && errno == EINTR);
		ret = (line != NULL);
		pclose(fp);
	}
	return ret;
}

// True while a task is in uv_can_set_up(). That can take as long as the user
// takes to type the password, and the other tasks keep running meanwhile.
static volatile bool setting_up = false;


/// @brief: uv_can_set_up() for the one task which holds *setting_up*
static char *set_up(bool force_set_up) {
	char *ret = NULL;
	char cmd[128];
	int current_baud = this->baudrate;

	// get the net dev baudrate. If dev was not available, baudrate will be 0.
	sprintf(cmd, "ip -det link show %s | grep bitrate | awk '{print $2}'", this->dev);
	if (popen_read_line(cmd, cmd, sizeof(cmd))) {
		current_baud = strtol(cmd, NULL, 0);
	}
	// If the net dev is not UP, force it to be set up by setting baudrate to incorrect value.
	sprintf(cmd, "ip link show %s | grep state | awk '{print $9}'", this->dev);
	if (popen_read_line(cmd, cmd, sizeof(cmd))) {
		if (strstr(cmd, "UP") != NULL) {
			current_baud = this->baudrate;
		}
		else if (strstr(cmd, "UNKNOWN") != NULL) {
			// virtual CAN bus can be in UNKNOWN state. Baudrate settings don't apply
			// on virtual busses, thus keep the netdev open
			this->baudrate = current_baud;
		}
		else {
			// Mark the baudrate to be set by closing and reopening the netdev connection
			current_baud = -1;
		}
	}

	if (this->baudrate != current_baud ||
			force_set_up) {
		if (this->state == CAN_STATE_OPEN) {
			// close the socket if one is open
			cclose();
		}
		// Bring the netdev down, configure the CAN parameters and bring it back
		// up. All four steps require root, so they are chained into a single
		// privileged shell invocation: that way the user is asked for the
		// password only once instead of once per command.
		char ipcmds[256];
		snprintf(ipcmds, sizeof(ipcmds),
				"ip link set dev %s down; "
				"ip link set %s type can bitrate %u; "
				"ip link set %s txqueuelen 1000; "
				"ip link set dev %s up",
				this->dev, this->dev, this->baudrate, this->dev, this->dev);

		// In GUI mode escalate with pkexec, which pops up a native password
		// dialog; otherwise use sudo, which prompts on the controlling terminal.
		char privcmd[384];
		snprintf(privcmd, sizeof(privcmd), "%s sh -c \"%s\"",
				can_gui_password ? "pkexec" : "sudo", ipcmds);
		PRINT("%s\n", privcmd);
		if (system(privcmd));
	}

	/* open socket */
	if (!copen()) {
		ret = "Couldn't open the connection to the CAN network.";
		PRINT("%s\n", ret);
		this->state = CAN_STATE_FAULT;
	}

	return ret;
}


char *uv_can_set_up(bool force_set_up) {
	// one at a time: a second one would ask for the password again. It waits
	// and then finds the interface up. Nobody can hold this before the scheduler
	// is started, so the delay is never called without it.
	while (__atomic_exchange_n(&setting_up, true, __ATOMIC_ACQ_REL)) {
		uv_rtos_task_delay(10);
	}
	char *ret = set_up(force_set_up);
	__atomic_store_n(&setting_up, false, __ATOMIC_RELEASE);
	return ret;
}


bool uv_can_set_baudrate(uv_can_channels_e channel, unsigned int baudrate) {
	bool ret = true;
	this->baudrate = baudrate;
	strcpy(this->dev, channel);

	// find out the names of network interfaces
	this->dev_count = 0;
	struct if_nameindex *ind, *indd = 0;
	ind = indd = if_nameindex();
	while(ind != NULL && ind->if_name != NULL &&
			this->dev_count < DEV_COUNT_MAX) {
		strcpy(this->devs[this->dev_count++], ind->if_name);
		ind++;
	}
	if_freenameindex(indd);

	return ret;
}


unsigned int uv_can_get_baudrate(uv_can_channels_e channel) {
	return this->baudrate;
}


unsigned int uv_can_get_netdev_baudrate(uv_can_channels_e channel) {
	unsigned int ret = 0;
	char cmd[128];

	// the name ends up on a command line; anything the kernel would not accept
	// as an interface name has no baudrate to report anyway
	if (ifname_valid(channel)) {
		snprintf(cmd, sizeof(cmd),
				"ip -det link show %s 2>/dev/null | grep bitrate | awk '{print $2}'",
				channel);
		if (popen_read_line(cmd, cmd, sizeof(cmd))) {
			long baud = strtol(cmd, NULL, 0);
			if (baud > 0) {
				ret = (unsigned int) baud;
			}
			else {
			}
		}
		else {
		}
	}
	else {
	}

	return ret;
}


struct timeval uv_can_get_rx_time(void) {
	return this->lastrxtime;
}

bool uv_can_is_connected(void) {
	return (this->state == CAN_STATE_OPEN);
}


#endif


uv_errors_e uv_can_config_rx_message(uv_can_channels_e channel,
		unsigned int id,
		unsigned int mask,
		uv_can_msg_types_e type) {

	// SocketCAN doesn't support message filtering, this function does nothing.

	return ERR_NONE;
}


uv_errors_e uv_can_config_rx_message_no_callb(
		uv_can_channels_e chn,
		unsigned int id,
		unsigned int mask,
		uv_can_msg_types_e type) {

	return ERR_NONE;
}


uv_errors_e uv_can_set_rx_all(uv_can_channels_e chn, bool value) {
	// A SocketCAN raw socket already receives everything on its interface —
	// nothing here filters in the first place, so there is nothing to open up.
	(void) chn;
	(void) value;
	return ERR_NONE;
}


/// @brief: True when *name* is safe to hand to the shell as an interface name.
/// It may be user input on its way into a command line, and the kernel would
/// not take anything else anyway.
static bool ifname_valid(const char *name) {
	bool ret = ((name != NULL) && (name[0] != '\0') &&
			(strlen(name) < UV_CAN_IFNAME_MAX_LEN));
	for (size_t i = 0; (ret) && (name[i] != '\0'); i++) {
		char c = name[i];
		if (!(((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) ||
				((c >= '0') && (c <= '9')) || (c == '_') || (c == '-'))) {
			ret = false;
		}
		else {
		}
	}
	return ret;
}


/// @brief: Runs *inner* as a shell command with whatever privilege escalation
/// this machine will give up most quietly, keeping the last line of output as
/// the explanation if every attempt fails.
///
/// Trying the silent options first means a machine set up for passwordless sudo
/// never sees a prompt at all, and whatever went wrong is reported rather than
/// swallowed — "nothing happened" is the worst possible answer.
///
/// sudo asking for the password on the terminal is the last resort, only for when
/// there is no graphical prompt to be had. In a graphical session nobody is
/// looking at the terminal, and waiting there would freeze the UI, for example
/// after the user cancels the graphical prompt.
static bool run_privileged(const char *inner, char *err, size_t err_len) {
	const char *prefixes[3];
	uint8_t n = 0;
	bool ret = false;

	if (geteuid() == 0) {
		prefixes[n++] = "";
	}
	else {
		prefixes[n++] = "sudo -n ";
		if (((getenv("DISPLAY") != NULL) || (getenv("WAYLAND_DISPLAY") != NULL)) &&
				(system("command -v pkexec >/dev/null 2>&1") == 0)) {
			prefixes[n++] = "pkexec ";
		}
		else {
			prefixes[n++] = "sudo ";
		}
	}

	char out[256] = { '\0' };
	for (uint8_t i = 0; (i < n) && !ret; i++) {
		char cmd[640];
		snprintf(cmd, sizeof(cmd), "%ssh -c '%s' 2>&1", prefixes[i], inner);
		FILE *f = popen(cmd, "r");
		if (f != NULL) {
			// keep the last line: that is where ip puts its complaint.
			// The scheduler's tick interrupts the read (see popen_read_line()),
			// which must not be taken for the end of the output: closing the
			// pipe early loses the explanation and can kill the command.
			char line[256];
			bool eof = false;
			while (!eof) {
				errno = 0;
				if (fgets(line, sizeof(line), f) != NULL) {
					line[strcspn(line, "\r\n")] = '\0';
					if (line[0] != '\0') {
						strcpy(out, line);
					}
					else {
					}
				}
				else if (ferror(f) && (errno == EINTR)) {
					clearerr(f);
				}
				else {
					eof = true;
				}
			}
			if (pclose(f) == 0) {
				ret = true;
			}
			else {
			}
		}
		else {
		}
	}

	if (!ret && (err != NULL)) {
		if (out[0] != '\0') {
			snprintf(err, err_len, "%s", out);
		}
		else {
			snprintf(err, err_len, "Command failed (no privileges?).");
		}
	}
	else {
	}

	return ret;
}


bool uv_can_create_vcan(const char *name, char *err, size_t err_len) {
	bool ret = false;
	if (err != NULL) {
		err[0] = '\0';
	}
	else {
	}

	if (!ifname_valid(name)) {
		if (err != NULL) {
			snprintf(err, err_len, "'%s' is not a usable interface name "
					"(letters, digits, '_' and '-', under %d characters).",
					(name != NULL) ? name : "", UV_CAN_IFNAME_MAX_LEN);
		}
		else {
		}
	}
	else {
		// vcan may not be loaded yet on a machine that has never used one, and
		// an interface that is already there is not an error: what matters is
		// that it exists and is up when this returns
		char inner[320];
		snprintf(inner, sizeof(inner),
				"modprobe vcan 2>/dev/null; "
				"ip link show %s >/dev/null 2>&1 || "
				"ip link add dev %s type vcan; "
				"ip link set up %s",
				name, name, name);
		ret = run_privileged(inner, err, err_len);
	}
	return ret;
}


bool uv_can_delete_vcan(const char *name, char *err, size_t err_len) {
	bool ret = false;
	if (err != NULL) {
		err[0] = '\0';
	}
	else {
	}

	if (!ifname_valid(name)) {
		if (err != NULL) {
			snprintf(err, err_len, "'%s' is not a usable interface name.",
					(name != NULL) ? name : "");
		}
		else {
		}
	}
	else {
		char inner[320];
		snprintf(inner, sizeof(inner),
				"ip link show %s >/dev/null 2>&1 && ip link del dev %s; "
				"! ip link show %s >/dev/null 2>&1",
				name, name, name);
		ret = run_privileged(inner, err, err_len);
	}
	return ret;
}


uv_errors_e _uv_can_init() {
	uv_errors_e ret = ERR_NONE;

	// CAN is already initialized. Connection will be opened when baudrate is set.
	uv_ring_buffer_init(&this->rx_buffer, this->rx_buffer_data,
			sizeof(this->rx_buffer_data) / sizeof(this->rx_buffer_data[0]),
			sizeof(this->rx_buffer_data[0]));

#if CONFIG_TERMINAL_CAN
	uv_ring_buffer_init(&this->char_buffer, this->char_buffer_data,
			CONFIG_TERMINAL_BUFFER_SIZE, sizeof(char));
#if !CONFIG_CANOPEN
	uv_can_config_rx_message(CAN0, UV_TERMINAL_CAN_RX_ID + uv_get_id(),
			CAN_ID_MASK_DEFAULT, CAN_STD);
#endif
#endif
	this->rx_callback = NULL;

	if (this->baudrate == 0) {
		// if the baudrate was not yet set, set it. This causes the SocketCAN to be opened
		uv_can_set_baudrate(this->dev, this->baudrate);
	}

	return ret;
}



#if CONFIG_TERMINAL_CAN
uv_errors_e uv_can_get_char(char *dest) {
	return uv_ring_buffer_pop(&this->char_buffer, dest);
}
#endif


uv_errors_e uv_can_add_rx_callback(uv_can_channels_e channel,
		bool (*callback_function)(void *user_ptr, uv_can_msg_st *msg)) {
	this->rx_callback = callback_function;

	return ERR_NONE;
}



static uv_errors_e uv_can_send_message(uv_can_channels_e channel, uv_can_message_st* message) {
	uv_errors_e ret = ERR_NONE;

	if (setting_up) {
		// another task is bringing the interface up. Waiting for it here could
		// stall the HAL task or the UI behind a password dialog.
		ret = ERR_HARDWARE_NOT_SUPPORTED;
	}
	else if (this->state == CAN_STATE_INIT) {
		uv_can_set_up(false);
	}
	else {
	}

	if ((ret == ERR_NONE) && (this->state == CAN_STATE_OPEN)) {
		int retval;
		struct can_frame frame;
		frame.can_id = message->id | ((message->type == CAN_EXT) ? CAN_EFF_FLAG : 0);
		frame.can_dlc = message->data_length;
		memcpy(frame.data, message->data_8bit, message->data_length);

		retval = write(this->soc, &frame, sizeof(struct can_frame));
		if (retval != sizeof(struct can_frame) && errno == ENETDOWN) {
			// try to set the net dev up
			uv_can_set_up(false);
			retval = write(this->soc, &frame, sizeof(struct can_frame));
		}
		// ENOBUFS means the netdev's tx queue is full. That happens on bursts
		// such as SDO block transfers when the interface was brought up by
		// someone else with the kernel's default txqueuelen of 10. The queue
		// drains at bus speed (~0.5 ms per frame at 250 kbit/s), so wait and
		// retry instead of dropping the frame. Give up after ~200 ms, which
		// only happens when nothing drains the queue (no ACK on the bus).
		for (uint32_t i = 0;
				retval != sizeof(struct can_frame) && errno == ENOBUFS && i < 200;
				i++) {
			struct timespec ts = { 0, 1000000 };
			while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
			}
			retval = write(this->soc, &frame, sizeof(struct can_frame));
		}
		// Only inspect errno when the write actually failed. A successful write
		// leaves errno untouched, so it may hold a stale value from an earlier
		// unrelated syscall (e.g. ENOTTY from the isatty() in the logging macros
		// once stdout is a pipe) that must not be misreported as a CAN error.
		if (retval != sizeof(struct can_frame) &&
				errno != EINTR &&
				errno != EAGAIN &&
				errno != ENOENT) {
			PRINT("Sending a message with ID of 0x%x resulted in a CAN error: %u , %s***\n",
					message->id, errno, strerror(errno));
			ret = ERR_HARDWARE_NOT_SUPPORTED;
		}
		else {

		}
	}

	return ret;
}



/// @brief: Puts the characters of a terminal message into the terminal's own
/// buffer. Returns true when *msg* was one, false when it is left for the
/// CANopen stack.
static bool receive_terminal(uv_can_msg_st *msg) {
	bool ret = false;
#if CONFIG_TERMINAL_CAN
	if (msg->id == UV_TERMINAL_CAN_RX_ID + uv_canopen_get_our_nodeid() &&
			msg->type == CAN_STD &&
			msg->data_8bit[0] == 0x22 &&
			msg->data_8bit[1] == (UV_TERMINAL_CAN_INDEX & 0xFF) &&
			msg->data_8bit[2] == UV_TERMINAL_CAN_INDEX >> 8 &&
			msg->data_8bit[3] == UV_TERMINAL_CAN_SUBINDEX &&
			msg->data_length > 4) {
		uint8_t i;
		for (i = 0; i < msg->data_length - 4; i++) {
			uv_ring_buffer_push(&this->char_buffer,
					(char*) &msg->data_8bit[4 + i]);
		}
		ret = true;
	}
#else
	(void) msg;
#endif
	return ret;
}


uv_errors_e uv_can_send_flags(uv_can_channels_e chn, uv_can_msg_st *msg,
		can_send_flags_e flags) {
	uv_errors_e ret = ERR_NONE;
	uv_disable_int();
	if (flags & CAN_SEND_FLAGS_LOCAL) {
		// handled as if received from the bus, terminal characters included,
		// so a terminal session arriving by remote CAN is heard as well
		if (!receive_terminal(msg)) {
			ret = uv_ring_buffer_push(&this->rx_buffer, msg);
		}
		else {
		}
	}
	if ((flags & CAN_SEND_FLAGS_SYNC) ||
			(flags & CAN_SEND_FLAGS_NORMAL)) {
		ret = uv_can_send_message(chn, msg);
	}
	if (!(flags & CAN_SEND_FLAGS_NO_TX_CALLB) &&
			(this->tx_callb != NULL)) {
		this->tx_callb(__uv_get_user_ptr(), msg, flags);
	}

	uv_enable_int();
	return ret;
}


uv_errors_e uv_can_pop_message(uv_can_channels_e channel, uv_can_message_st *message) {
	uv_errors_e ret = uv_ring_buffer_pop(&this->rx_buffer, message);
	return ret;
}



uv_errors_e uv_can_reset(uv_can_channels_e channel) {
	return ERR_NONE;
}



/// @brief: Inner hal step function which is called in rtos hal task
void _uv_can_hal_step(unsigned int step_ms) {
	if (this->state == CAN_STATE_OPEN) {
		bool go = true;
		while (go) {
			struct can_frame frame_rd;
			int recvbytes = 0;

			struct timeval timeout = {0, 0};
			fd_set readSet;
			FD_ZERO(&readSet);
			FD_SET(this->soc, &readSet);

			go = false;

			if (select((this->soc + 1), &readSet, NULL, NULL, &timeout) >= 0) {
				if (FD_ISSET(this->soc, &readSet)) {
					recvbytes = read(this->soc, &frame_rd, sizeof(struct can_frame));

					if(recvbytes > 0) {
						uv_can_msg_st msg;
						if (frame_rd.can_id & CAN_ERR_FLAG) {
							// error frame
							msg.id = frame_rd.can_id & CAN_ERR_MASK;
							msg.type = CAN_ERR;
						}
						else if (frame_rd.can_id & CAN_EFF_FLAG) {
							// extended frame
							msg.id = frame_rd.can_id & CAN_EFF_MASK;
							msg.type = CAN_EXT;
						}
						else {
							// standard frame
							msg.id = frame_rd.can_id & CAN_SFF_MASK;
							msg.type = CAN_STD;
						}
						msg.data_length = frame_rd.can_dlc;
						memcpy(msg.data_8bit, frame_rd.data, msg.data_length);

						if (this->rx_callback != NULL &&
								!this->rx_callback(__uv_get_user_ptr(), &msg)) {

						}
						else {
							// terminal characters are sent to their specific buffer
							if (receive_terminal(&msg)) {
							}
							else if (uv_ring_buffer_push(&this->rx_buffer, &msg) != ERR_NONE) {
								PRINT("** CAN RX buffer full**\n");
								fflush(stdout);
							}
							else {
							}
						}


						go = true;
#if defined(SIOCGSTAMP)
						ioctl(this->soc, SIOCGSTAMP, &this->lastrxtime);
#else
						ioctl(this->soc, SIOCGSTAMP_OLD, &this->lastrxtime);
#endif
					}
					else if (recvbytes == -1) {
						PRINT("*** CAN RX error: %u , %s***\n",
								errno, strerror(errno));
						if (errno == ENETDOWN) {
							PRINT("The network is down. Initialize the network with command:\n\n"
									"sudo ip link set CHANNEL type can bitrate BAUDRATE txqueuelen 1000\n\n"
									"And open the network with command:\n\n"
									"sudo ip link set dev CHANNEL up\n\n"
									"After that you can communicate with the device.\n");
							// exit the program to prevent further error messages
							exit(0);
						}
					}
				}
			}
		}
	}
}


void uv_can_clear_rx_buffer(uv_can_channels_e channel) {
	uv_ring_buffer_clear(&this->rx_buffer);
}



uv_can_errors_e uv_can_get_error_state(uv_can_channels_e channel) {
	if (channel) {};
	uv_can_errors_e e = CAN_ERROR_ACTIVE;

	if (this->state == CAN_STATE_INIT ||
			this->state == CAN_STATE_FAULT) {
		e = CAN_ERROR_BUS_OFF;
	}
	return e;
}


void uv_can_clear_rx_messages(uv_can_chn_e chn) {
	if (chn);
}



#endif
