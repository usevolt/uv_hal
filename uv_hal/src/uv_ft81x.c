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



#include "uv_ft81x.h"
#include "uv_ui_common.h"
#include "uv_gpio.h"
#include "uv_rtos.h"
#include "uv_w25q128.h"
#include "ui/uv_uifont.h"
#include "uv_terminal.h"
#include "uv_wdt.h"
#include <string.h>


#if CONFIG_FT81X


#if !CONFIG_TARGET_LINUX && !CONFIG_TARGET_WIN



#define READ8_LEN						5
#define READ16_LEN						6
#define READ32_LEN						8
#define WRITE8_LEN						4
#define WRITE16_LEN						5
#define WRITE32_LEN						7
#define DRAW_LINE_BUF_LEN				6
// glyphs are translated and streamed to RAM_CMD in small chunks of this many
// bytes, so a drawn text line needs only a tiny stack buffer regardless of its
// length (lines themselves are not length-limited anymore)
#define DRAW_LINE_GLYPH_CHUNK			32
#define FONT_METRICS_BASE_ADDR			0x201EE0
#define FONT_METRICS_FONT_LEN			148
#define FONT_METRICS_CHAR_WIDTH_OFFSET	0
#define FONT_METRICS_FONT_HEIGHT_OFFSET	140


/// @brief: Prefixes are the first 2 bytes sent to the device
typedef enum {
	FT81X_PREFIX_READ = 0x00,
	FT81X_PREFIX_WRITE = 0x80,
	FT81X_PREFIX_CMD = 0x40
} ft81x_rwcmd_prefix_e;


typedef enum {
	HOSTCMD_ACTIVE 				= 0x0,
	HOSTCMD_STANDBY 			= 0x41,
	HOSTCMD_SLEEP 				= 0x42,
	HOSTCMD_PWRDOWN 			= 0x43,
	HOSTCMD_PD_ROMS 			= 0x49,
	HOSTCMD_CLKEXT 				= 0x44,
	HOSTCMD_CLKINT 				= 0x48,
	HOSTCMD_CLKSEL 				= 0x61,
	HOSTCMD_RST_PULSE 			= 0x68,
	HOSTCMD_PINDRIVE 			= 0x70,
	HOSTCMD_PIN_PD_STATE 		= 0x71
} ft81x_hostcmds_e;


typedef enum {
	MEMMAP_RAM_G_BEGIN 			= 0x000000,
	MEMMAP_RAM_G_END 			= 0x0FFFFF,
	MEMMAP_ROM_FONT_BEGIN 		= 0x1E0000,
	MEMMAP_ROM_FONT_END 		= 0x2FFFFB,
	MEMMAP_ROM_FONT_ADDR_BEGIN 	= 0x2FFFFC,
	MEMMAP_ROM_FONT_ADDR_END 	= 0x2FFFFF,
	MEMMAP_RAM_DL_BEGIN 		= 0x300000,
	MEMMAP_RAM_DL_END 			= 0x301FFF,
	MEMMAP_RAM_REG_BEGIN 		= 0x302000,
	MEMMAP_RAM_REG_END 			= 0x302FFF,
	MEMMAP_RAM_CMD_BEGIN 		= 0x308000,
	MEMMAP_RAM_CMD_END 			= 0x309000
} ft81x_memmap_e;

#define RAMDL_SIZE		FT81X_RAMDL_SIZE
#define RAMCMD_SIZE		0x1000

typedef enum {
	REG_ID 						= 0x302000,
	REG_FRAMES 					= 0x302004,
	REG_CLOCK 					= 0x302008,
	REG_FREQUENCY 				= 0x30200C,
	REG_RENDERMODE 				= 0x302010,
	REG_SNAPY 					= 0x302014,
	REG_SNAPSHOT 				= 0x302018,
	REG_SNAPFORMAT 				= 0x30201C,
	REG_CPURESET 				= 0x302020,
	REG_TAP_CRC 				= 0x302024,
	REG_TAP_MASK 				= 0x302028,
	REG_HCYCLE 					= 0x30202C,
	REG_HOFFSET 				= 0x302030,
	REG_HSIZE 					= 0x302034,
	REG_HSYNC0 					= 0x302038,
	REG_HSYNC1 					= 0x30203C,
	REG_VCYCLE 					= 0x302040,
	REG_VOFFSET 				= 0x302044,
	REG_VSIZE 					= 0x302048,
	REG_VSYNC0 					= 0x30204C,
	REG_VSYNC1 					= 0x302050,
	REG_DLSWAP 					= 0x302054,
	REG_ROTATE 					= 0x302058,
	REG_OUTBITS 				= 0x30205C,
	REG_DITHER 					= 0x302060,
	REG_SWIZZLE 				= 0x302064,
	REG_CSPREAD 				= 0x302068,
	REG_PCLK_POL 				= 0x30206C,
	REG_PCLK 					= 0x302070,
	REG_TAG_X 					= 0x302074,
	REG_TAG_Y 					= 0x302078,
	REG_TAG 					= 0x30207C,
	REG_VOL_PB 					= 0x302080,
	REG_VOL_SOUND 				= 0x302084,
	REG_SOUND 					= 0x302088,
	REG_PLAY 					= 0x30208C,
	REG_GPIO_DIR 				= 0x302090,
	REG_GPIO 					= 0x302094,
	REG_GPIOX_DIR 				= 0x302098,
	REG_GPIOX 					= 0x30209C,
	REG_INT_FLAGS 				= 0x3020A8,
	REG_INT_EN 					= 0x3020AC,
	REG_INT_MASK 				= 0x3020B0,
	REG_PLAYBACK_START 			= 0x3020B4,
	REG_PLAYBACK_LENGTH 		= 0x3020B8,
	REG_PLAYBACK_READPTR 		= 0x3020BC,
	REG_PLAYBACK_FREQ 			= 0x3020C0,
	REG_PLAYBACK_FORMAT 		= 0x3020C4,
	REG_PLAYBACK_LOOP 			= 0x3020C8,
	REG_PLAYBACK_PLAY 			= 0x3020CC,
	REG_PWM_HZ 					= 0x3020D0,
	REG_PWM_DUTY 				= 0x3020D4,
	REG_MACRO_0 				= 0x3020D8,
	REG_MACRO_1 				= 0x3020DC,
	REG_CMD_READ 				= 0x3020F8,
	REG_CMD_WRITE 				= 0x3020FC,
	REG_CMD_DL 					= 0x302100,
	REG_TOUCH_MODE 				= 0x302104,
	REG_TOUCH_ADC_MODE 			= 0x302108,
	REG_TOUCH_CHARGE 			= 0x30210C,
	REG_TOUCH_SETTLE 			= 0x302110,
	REG_TOUCH_OVERSAMPLE 		= 0x302114,
	REG_TOUCH_RZTHRES 			= 0x302118,
	REG_TOUCH_RAW_XY 			= 0x30211C,
	REG_TOUCH_RZ 				= 0x302120,
	REG_TOUCH_SCREEN_XY 		= 0x302124,
	REG_TOUCH_TAG_ZY 			= 0x302128,
	REG_TOUCH_TAG 				= 0x30212C,
	REG_TOUCH_TAG1_XY 			= 0x302130,
	REG_TOUCH_TAG1 				= 0x302134,
	REG_TOUCH_TAG2_XY 			= 0x302138,
	REG_TOUCH_TAG2 				= 0x30213C,
	REG_TOUCH_TAG3_XY 			= 0x302140,
	REG_TOUCH_TAG3 				= 0x302144,
	REG_TOUCH_TAG4_XY 			= 0x302148,
	REG_TOUCH_TAG4 				= 0x30214C,
	REG_TOUCH_TRANSFORM_A 		= 0x302150,
	REG_TOUCH_TRANSFORM_B 		= 0x302154,
	REG_TOUCH_TRANSFORM_C 		= 0x302158,
	REG_TOUCH_TRANSFORM_D 		= 0x30215C,
	REG_TOUCH_TRANSFORM_E 		= 0x302160,
	REG_TOUCH_TRANSFORM_F 		= 0x302164,
	REG_TOUCH_CONFIG 			= 0x302168,
	REG_CTOUCH_TOUCH4_X 		= 0x30216C,
	REG_BIST_EN 				= 0x302174,
	REG_TRIM 					= 0x302180,
	REG_ANA_COMP 				= 0x302184,
	REG_SPI_WIDTH 				= 0x302188,
	REG_TOUCH_DIRECT_XY 		= 0x30218C,
	REG_TOUCH_DIRECT_Z1Z2 		= 0x302190,
	REG_DATESTAMP 				= 0x302564,
	REG_CMDB_SPACE 				= 0x302574,
	REG_CMDB_WRITE 				= 0x302578,
	REG_MEDIAFIFO_READ			= 0x309014,
	REG_MEDIAFIFO_WRITE			= 0x309018
} ft81x_reg_e;


// DISPLAY LIST COMMANDS
#define ALPHA_FUNC_NEVER	0
#define ALPHA_FUNC_LESS		1
#define ALPHA_FUNC_LEQUAL	2
#define ALPHA_FUNC_GREATER	3
#define ALPHA_FUNC_GEQUAL	4
#define ALPHA_FUNC_EQUAL	5
#define ALPHA_FUNC_NOTEQUAL	6
#define ALPHA_FUNC_ALWAYS	7

#define BEGIN_BITMAPS		1
#define BEGIN_POINTS		2
#define BEGIN_LINES			3
#define BEGIN_LINE_STRIP	4
#define BEGIN_EDGE_STRIP_R	5
#define BEGIN_EDGE_STRIP_L	6
#define BEGIN_EDGE_STRIP_A	7
#define BEGIN_EDGE_STRIP_B	8
#define BEGIN_RECTS			9

#define BITMAP_LAYOUT_ARGB1555			0
#define BITMAP_LAYOUT_L1				1
#define BITMAP_LAYOUT_L4				2
#define BITMAP_LAYOUT_L8				3
#define BITMAP_LAYOUT_RGB332			4
#define BITMAP_LAYOUT_ARGB2				5
#define BITMAP_LAYOUT_ARGB4				6
#define BITMAP_LAYOUT_RGB565			7
#define BITMAP_LAYOUT_TEXT8X8			9
#define BITMAP_LAYOUT_TEXTVGA			10
#define BITMAP_LAYOUT_BARGRAPH			11
#define BITMAP_LAYOUT_PALETTED565		14
#define BITMAP_LAYOUT_PALETTED4444		15
#define BITMAP_LAYOUT_PALETTED8			16
#define BITMAP_LAYOUT_L2				17

#define BITMAP_SIZE_FILTER_NEAREST		0
#define BITMAP_SIZE_FILTER_BILINEAR		1
#define BITMAP_SIZE_WRAP_REPEAT			1
#define BITMAP_SIZE_WRAP_BORDER			0

#define BLEND_FUNC_ZERO					0
#define BLEND_FUNC_ONE					1
#define BLEND_FUNC_SRC_ALPHA			2
#define BLEND_FUNC_DST_ALPHA			3
#define BLEND_FUNC_ONE_MINUS_SRC_ALPHA	4
#define BLEND_FUNC_ONE_MINUS_DEST_ALPHA	5

#define MACRO_0							0
#define MACRO_1							1

#define STENCIL_FUNC_NEVER				0
#define STENCIL_FUNC_LESS				1
#define STENCIL_FUNC_LEQUAL				2
#define STENCIL_FUNC_GREATER			3
#define STENCIL_FUNC_GEQUAL				4
#define STENCIL_FUNC_EQUAL				5
#define STENCIL_FUNC_NOTEQUAL			6
#define STENCIL_FUNC_ALWAYS				7

#define STENCIL_OP_ZERO					0
#define STENCIL_OP_KEEP					1
#define STENCIL_OP_REPLACE				2
#define STENCIL_OP_INCR					3
#define STENCIL_OP_DECR					4
#define STENCIL_OP_INVERT				5

#define OPT_RGB565						0
#define OPT_MONO						1
#define OPT_NODL						2
#define OPT_MEDIAFIFO					16

#define ALPHA_FUNC(func,ref) 								((0x9 << 24) | ((func) << 8) | (ref))
#define BEGIN(prim)											((0x1F << 24) | (prim))
#define BITMAP_HANDLE(handle) 								((0x5 << 24) | (handle))
#define BITMAP_LAYOUT_H(linestride, height) 				((0x28 << 24) | ((linestride) << 2) | (height))
#define BITMAP_LAYOUT(format, linestride, height)			((0x7 << 24) | ((format) << 19) | ((linestride & 1023) << 9) | (height & 511))
#define BITMAP_SIZE(filter, wrapx, wrapy, width, height)	((0x8 << 24) | ((filter) << 20) | ((wrapx) << 19) | ((wrapy) << 18) | ((width & 511) << 9) | (height & 511))
#define BITMAP_SIZE_H(width, height)						((0x29 << 24) | ((width) << 2) | (height))
#define BITMAP_SOURCE(addr)									((0x1 << 24) | (addr))
#define BITMAP_TRANSFORM_A(a)								((0x15 << 24) | (a))
#define BITMAP_TRANSFORM_B(b)								((0x16 << 24) | (b))
#define BITMAP_TRANSFORM_C(c)								((0x17 << 24) | (c))
#define BITMAP_TRANSFORM_D(d)								((0x18 << 24) | (d))
#define BITMAP_TRANSFORM_E(e)								((0x19 << 24) | (e))
#define BITMAP_TRANSFORM_F(f)								((0x1A << 24) | (f))
#define BLEND_FUNC(src, dst)								((0xB << 24) | ((src) << 3) | (dst))
#define CALL(dest)											((0x1D << 24) | (dest))
#define CELL(cell)											((0x6 << 24) | (cell))
#define CLEAR(color, stencil, tag)							((0x26 << 24) | ((color) << 2) | ((stencil) << 1) | (tag))
#define CLEAR_COLOR_A(alpha)								((0xF << 24) | (alpha))
#define CLEAR_COLOR_RGB(r, g, b)							((0x2 << 24) | ((r) << 16) | ((g) << 8) | (b))
#define CLEAR_STENCIL(s)									((0x11 << 24) | (s))
#define CLEAR_TAG(t)										((0x12 << 24) | (t))
#define COLOR_A(alpha)										((0x10 << 24) | (alpha))
#define COLOR_MASK(r, g, b, a)								((0x20 << 24) | ((r) << 3) | ((g) << 2) | ((b) << 1) | (a))
#define COLOR_RGB(r, g, b)									((0x4 << 24) | ((r) << 16) | ((g) << 8) | (b))
#define DISPLAY()											(0)
#define END()												(0x21 << 24)
#define JUMP(dest)											((0x1E << 24) | (dest))
#define LINE_WIDTH(width)									((0xE << 24) | (width))
#define MACRO(m)											((0x25 << 24) | (m))
#define NOP()												(0x2D << 24)
#define PALETTE_SOURCE(addr)								((0x2A << 24) | (addr))
#define POINT_SIZE(size)									((0xD << 24) | (size))
#define RESTORE_CONTENT()									(0x23 << 24)
#define RETURN()											(0x24 << 24)
#define SAVE_CONTENT()										(0x22 << 24)
#define SCISSOR_SIZE(width, height)							((0x1C << 24) | ((width) << 12) | (height))
#define SCISSORS_XY(x, y)									((0x1B << 24) | ((x) << 11) | (y))
#define STENCIL_FUNC(func, ref, mask)						((0xA << 24) | ((func) << 16) | ((ref) << 8) | (mask))
#define STENIL_MASK(mask)									((0x13 << 24) | (mask))
#define STENCIL_OP(sfail, spass)							((0xC << 24) | ((sfail) << 3) | (spass))
#define TAG(s)												((0x3 << 24) | (s))
#define TAG_MASK(mask)										((0x14 << 24) | (mask))
#define VERTEX2F(x, y)										((0x1 << 30) | ((x) << 15) | (y))
#define VERTEX2II(x, y, handle, cell)						((0x2 << 30) | ((x) << 21) | ((y) << 12) | ((handle) << 7) | (cell))
#define VERTEX_FORMAT(frac)									((0x27 << 24) | (frac))
#define VERTEX_TRANSLATE_X(x)								((0x2B << 24) | (x))
#define VERTEX_TRANSLATE_Y(y)								((0x2C << 24) | (y))


typedef enum {
	CMD_DLSTART = 		0xFFFFFF00,
	CMD_SWAP = 			0xFFFFFF01,
	CMD_COLDSTART = 	0xFFFFFF32,
	CMD_INTERRUPT = 	0xFFFFFF02,
	CMD_APPEND = 		0xFFFFFF1E,
	CMD_REGREAD = 		0xFFFFFF19,
	CMD_MEMWRITE = 		0xFFFFFF1A,
	CMD_INFLATE = 		0xFFFFFF22,
	CMD_LOADIMAGE = 	0xFFFFFF24,
	CMD_MEDIAFIFO = 	0xFFFFFF39,
	CMD_PLAYVIDEO = 	0xFFFFFF3A,
	CMD_VIDEOSTART = 	0xFFFFFF40,
	CMD_VIDEOFRAME = 	0xFFFFFF41,
	CMD_MEMCRC = 		0xFFFFFF18,
	CMD_MEMZERO = 		0xFFFFFF1C,
	CMD_MEMSET = 		0xFFFFFF1B,
	CMD_MEMCPY = 		0xFFFFFF1D,
	CMD_BUTTON = 		0xFFFFFF0D,
	CMD_CLOCK = 		0xFFFFFF14,
	CMD_FGCOLOR = 		0xFFFFFF0A,
	CMD_BGCOLOR = 		0xFFFFFF09,
	CMD_GRADCOLOR = 	0xFFFFFF34,
	CMD_GAUGE = 		0xFFFFFF13,
	CMD_GRADIENT = 		0xFFFFFF0B,
	CMD_KEYS = 			0xFFFFFF0E,
	CMD_PROGRESS = 		0xFFFFFF0F,
	CMD_SCROLLBAR = 	0xFFFFFF11,
	CMD_SLIDER = 		0xFFFFFF10,
	CMD_DIAL = 			0xFFFFFF2D,
	CMD_TOGGLE = 		0xFFFFFF12,
	CMD_TEXT = 			0xFFFFFF0C,
	CMD_SETBASE = 		0xFFFFFF38,
	CMD_NUMBER = 		0xFFFFFF2E,
	CMD_LOADIDENTITY = 	0xFFFFFF26,
	CMD_SETMATRIX = 	0xFFFFFF2A,
	CMD_GETMATRIX = 	0xFFFFFF33,
	CMD_GETPTR = 		0xFFFFFF23,
	CMD_GETPROPS = 		0xFFFFFF25,
	CMD_SCALE = 		0xFFFFFF28,
	CMD_ROTATE = 		0xFFFFFF29,
	CMD_TRANSLATE = 	0xFFFFFF27,
	CMD_CALIBRATE = 	0xFFFFFF15,
	CMD_SETROTATE = 	0xFFFFFF36,
	CMD_SPINNER = 		0xFFFFFF16,
	CMD_SCREENSAVER = 	0xFFFFFF2F,
	CMD_SKETCH = 		0xFFFFFF30,
	CMD_STOP = 			0xFFFFFF17,
	CMD_SETFONT = 		0xFFFFFF2B,
	CMD_SETFONT2 = 		0xFFFFFF3B,
	CMD_SETSCRATCH = 	0xFFFFFF3C,
	CMD_ROMFONT = 		0xFFFFFF3F,
	CMD_TRACK = 		0xFFFFFF2C,
	CMD_SNAPSHOT = 		0xFFFFFF1F,
	CMD_SNAPSHOT2 = 	0xFFFFFF37,
	CMD_SETBITMAP = 	0xFFFFFF43,
	CMD_LOGO = 			0xFFFFFF31
} ft81x_cmds_e;


#define _DEBUG		0

#if defined(DEBUG)
#undef DEBUG
#endif
#if _DEBUG
#define DEBUG(...) printf(__VA_ARGS__)
#else
#define DEBUG(f_, ...) ;
#endif



static inline void writedl(uint32_t data);
static uint8_t read8(const ft81x_reg_e address);
static uint16_t read16(const ft81x_reg_e address);
static uint32_t read32(const ft81x_reg_e address);
static void writestr(const ft81x_reg_e address, const char *src, char *dest, const uint16_t len);
static void write8(const ft81x_reg_e address, uint8_t value);
static void write16(const ft81x_reg_e address, uint16_t value);
static void write32(const ft81x_reg_e address, uint32_t value);
static void writehostcmd(const ft81x_hostcmds_e hostcmd, uint8_t parameter);

static void init_values(void);
static void set_color(color_t c);
static void set_begin(uint8_t begin_type);
static void set_point_size(uint16_t diameter);
static void set_line_diameter(const uint16_t diameter);
static void set_font(const uint8_t font);
static void set_cell(const uint8_t cell);
static bool cmd_wait(void);
static void cmd_romfont(uint8_t bitmap_handle, uint8_t font_number);
static void draw_line(char *str, ui_font_st *font,
		int16_t x, int16_t y, ui_align_e align, color_t color, uint16_t len);



/// @brief: Strucutre for assigning coordinates to VERTEX2F macro.
/// Transforms signed coordinates to 15-bit space. Use **ux** and **uy**
/// unsigned formats for bitwise operations.
typedef struct {
	union {
		signed int sx	: 15;
		unsigned int ux	: 15;
	};
	int _reserved 	: 1;
	union {
		signed int sy	: 15;
		unsigned int uy	: 15;
	};
	int _reserved2	: 1;
} vertex2f_st;

/// @brief: Main FT81X data structure which contains the current values for
/// colors, etc.
typedef struct {
	uint32_t dl_index;
	uint32_t dl_index_max;
	color_st color;
	color_st clear_color;
	bool color_init;
	bool clear_color_init;
	uint8_t backlight;
	uint8_t begin_type;
	uint16_t point_diameter;
	uint16_t line_width;
	uint8_t font;
	uint8_t cell;
	// tells the next address for the co-processor ring buffer
	uint32_t cmdwriteaddr;
	struct {
		int16_t x;
		int16_t y;
		int16_t width;
		int16_t height;
	} mask;

} uv_ft81x_st;

ui_font_st ui_fonts[UI_MAX_FONT_COUNT];

// The external memory the media was loaded from, kept so an image can be read
// out again when a mirroring sink asks for it.
static uv_w25q128_st *media_exmem;

#if CONFIG_UI_REMOTE
// defined further down, next to the media loading they read back
static uint32_t ft81x_asset_size(uint8_t kind, const char *name);
static uint32_t ft81x_asset_read(uint8_t kind, const char *name,
		uint32_t offset, void *dest, uint32_t len);
#endif

uv_ft81x_st ft81x;
#define this (&ft81x)

/// @brief: Pixel clock divider written to REG_PCLK. Zero after a chip reset,
/// so reading it back tells if the chip has lost its configuration.
#define FT81X_PCLK_DIV			((uint8_t) ((60000000 / CONFIG_FT81X_PCLK_HZ) % 0x7F))

/// @brief: Maximum time to wait for the display list swap. A swap takes one
/// frame at most, so running out of this means that the chip is not working.
#define DLSWAP_TIMEOUT_MS		500

/// @brief: How many loaded bitmaps can be reloaded after the chip was reset
#ifndef CONFIG_FT81X_MEDIA_MAXCOUNT
#define CONFIG_FT81X_MEDIA_MAXCOUNT		64
#endif

/// @brief: The bitmaps that are loaded to RAM_G. A chip reset clears RAM_G, and
/// this is what tells which files have to be loaded there again. The filename is
/// kept to notice bitmaps whose memory has been taken to other use without
/// freeing them.
static struct {
	uv_uimedia_st *bitmap;
	const char *filename;
} media_reg[CONFIG_FT81X_MEDIA_MAXCOUNT];
static uint16_t media_reg_count = 0;
// true once a bitmap didn't fit in the list, i.e. the list is not complete
static bool media_reg_overflow = false;

// the chip is being started or recovered, i.e. recovery must not be started
static bool recovering = false;
// the content of the chip was found to be invalid, recover on the next frame
static bool recover_req = false;
// the whole screen has to be drawn again
static bool refresh_req = false;
// touchscreen calibration, which a chip reset clears
static ui_transfmat_st touch_mat;
static bool touch_mat_set = false;

static void ft81x_recover(void);

/// @brief: Defines the bitmap handle start for graphics
#define GRAPHIC_HANDLE			0
/// @brief: Defines the number of handles used for graphics
#define GRAPHIC_HANDLE_COUNT	FONT_HANDLE
/// @brief: defines the bitmap handle for the first font. All handles bigger than this
/// are reserved for fonts
#define FONT_HANDLE				(30 - UI_MAX_FONT_COUNT + 1)
#define FONT_HANDLE_DISABLED	UIBITMAP_DISABLED
/// @brief: Scratch handle for ft81x pre-processor
#define SCRATCH_HANDLE			31


static void init_values(void) {
	// initialize all values which should be initializes when swapping the dl buffer
	this->begin_type = 0xFF;
	this->point_diameter = 0xFFFF;
	this->line_width = 0xFFFF;
	this->font = 0xFF;
	this->cell = 0xFF;
	this->color_init = false;
	this->clear_color_init = false;
}



/// @brief: Resets the FT81X and configures everything that a reset clears: the
/// display registers, the backlight and the fonts. Media bitmaps are not loaded.
///
/// @return: True if the chip answered
static bool ft81x_start(void) {
	bool ret = false;

	this->dl_index = 0;
	this->mask.x = 0;
	this->mask.y = 0;
	this->mask.width = LCD_W_PX;
	this->mask.height = LCD_H_PX;
	init_values();

	// toggle PD pin to reset the FT81X
	uv_gpio_init_output(CONFIG_FT81X_PD_IO, true);
	uv_rtos_task_delay(300);
	UV_GPIO_SET(CONFIG_FT81X_PD_IO, false);
	uv_rtos_task_delay(100);
	UV_GPIO_SET(CONFIG_FT81X_PD_IO, true);
	uv_rtos_task_delay(100);

#if CONFIG_FT81X_SSEL_IO
	uv_gpio_init_output(CONFIG_FT81X_SSEL_IO, true);
#endif

	// FT81X is now in sleep state. Set it to active state
	writehostcmd(HOSTCMD_ACTIVE, 0);
	uv_rtos_task_delay(100);

	// read ID, should be 0x7C
	uint8_t id = read8(REG_ID);
	if (id == 0x7C) {

		// read co-processor command fifo buffer address.
		// Address is 0 only if power-on-reset happened,
		// otherwise it can be anything.
		this->cmdwriteaddr = read16(REG_CMD_WRITE);

		// configure display registers
		write16(REG_HCYCLE, CONFIG_FT81X_HCYCLE);
		write16(REG_HOFFSET, CONFIG_FT81X_HOFFSET);
		write16(REG_HSYNC0, CONFIG_FT81X_HSYNC0);
		write16(REG_HSYNC1, CONFIG_FT81X_HSYNC1);
		write16(REG_VCYCLE, CONFIG_FT81X_VCYCLE);
		write16(REG_VSYNC0, CONFIG_FT81X_VSYNC0);
		write16(REG_VSYNC1, CONFIG_FT81X_VSYNC1);
		write16(REG_SWIZZLE, 0);
		write16(REG_PCLK_POL, CONFIG_FT81X_PCLK_POL);
		write16(REG_CSPREAD, CONFIG_FT81X_CSPREAD);
		write16(REG_HSIZE, CONFIG_FT81X_HSIZE);
		write16(REG_VSIZE, CONFIG_FT81X_VSIZE);

		uv_ui_clear_impl(C(0xFFFFFFFF));
		uv_ui_dlswap_impl();

		write8(REG_PCLK, FT81X_PCLK_DIV);

		// set backlight PWM to half brightness
		write16(REG_PWM_HZ, CONFIG_FT81X_BACKLIGHT_PWM_FREQ_HZ);
		uv_ui_set_backlight(this->backlight);

		// enable DISPLAY pin
		write8(REG_GPIO_DIR, 0x80  | read8(REG_GPIO_DIR));
		write8(REG_GPIO, 0x80 | read8(REG_GPIO));

		uv_ui_dlswap_impl();



		// download font height data for normal fonts
		// Note: This modifies the bitmap handles to contain handles only to anti-aliased
		// fonts. This was made when implementing the bitmap drawing, but
		// was later noticed to be useless.
		for (int32_t i = 0; i < UI_MAX_FONT_COUNT; i++) {
			// we support only anti-aliased fonts starting from font index 26
			ui_fonts[i].index = 26 + i;
			ui_fonts[i].char_height = read32(FONT_METRICS_BASE_ADDR +
					(10 + i) * FONT_METRICS_FONT_LEN +
					FONT_METRICS_FONT_HEIGHT_OFFSET);
			ui_fonts[i].handle = FONT_HANDLE + i;
			ui_fonts[i].custom_metric_addr = 0;
			ui_fonts[i].custom_glyph_addr = 0;
			ui_fonts[i].custom_stride = 0;
			ui_fonts[i].custom_width = 0;
			printf("Font %u height: %u\n", i, ui_fonts[i].char_height);
			cmd_romfont(ui_fonts[i].handle, ui_fonts[i].index);
		}

		// let the project install custom fonts (ASCII + Nordic glyphs) over the
		// ROM fonts on the slots that render translatable text
		uv_ui_load_custom_fonts();
		ret = true;
	}
	else {
		printf("Couldn't read FT81X device ID.\n");
	}
	return ret;
}


bool uv_ui_init(void) {
	bool ret = false;

	this->dl_index_max = 0;
	this->backlight = 50;

	// nothing to recover yet, the chip is only being started
	recovering = true;
	bool started = ft81x_start();
	recovering = false;

	if (started) {
#if CONFIG_UI_REMOTE
		// a mirroring sink asks for images by name; this is what fetches them
		uv_ui_remote_set_asset_provider(&ft81x_asset_size, &ft81x_asset_read);
#endif

		// lastly wait until the screen is not pressed.
		uv_delay_st d;
		uv_delay_init(&d, 100);
		while (uv_ui_get_touch_impl(NULL, NULL)) {
			uv_delay(&d, 20);
			uv_rtos_task_delay(20);
			uv_wdt_update();
		}
		if (uv_delay_has_ended(&d)) {
			ret = true;
		}
	}
	else {
	}
	return ret;
}




#if CONFIG_FT81X_SSEL_IO
#define FT81X_SSELECT	uv_gpio_set(CONFIG_FT81X_SSEL_IO, false)
#define FT81X_SRELEASE	uv_gpio_set(CONFIG_FT81X_SSEL_IO, true)
#else
#define FT81X_SSELECT
#define FT81X_SRELEASE
#endif


static uint8_t read8(const ft81x_reg_e address) {
	spi_data_t wb[READ8_LEN] = {};
	spi_data_t rb[READ8_LEN] = {};
	wb[0] = FT81X_PREFIX_READ | ((address >> 16) & 0x3F);
	wb[1] = (address >> 8) & 0xFF;
	wb[2] = (address) & 0xFF;
	FT81X_SSELECT;
	uv_spi_readwrite_sync(CONFIG_FT81X_SPI_CHANNEL, CONFIG_FT81X_SSEL,
				wb, rb, 8, READ8_LEN);
	FT81X_SRELEASE;
	return (uint8_t) rb[4];
}



static uint16_t read16(const ft81x_reg_e address) {
	spi_data_t wb[READ16_LEN] = {};
	spi_data_t rb[READ16_LEN] = {};
	wb[0] = FT81X_PREFIX_READ | ((address >> 16) & 0x3F);
	wb[1] = (address >> 8) & 0xFF;
	wb[2] = address & 0xFF;
	FT81X_SSELECT;
	uv_spi_readwrite_sync(CONFIG_FT81X_SPI_CHANNEL, CONFIG_FT81X_SSEL, wb, rb, 8, READ16_LEN);
	FT81X_SRELEASE;
	uint16_t ret = rb[4] + (rb[5] << 8);
	return ret;
}



static uint32_t read32(const ft81x_reg_e address) {
	spi_data_t wb[READ32_LEN] = {};
	spi_data_t rb[READ32_LEN] = {};
	wb[0] = FT81X_PREFIX_READ | ((address >> 16) & 0x3F);
	wb[1] = (address >> 8) & 0xFF;
	wb[2] = (address) & 0xFF;
	FT81X_SSELECT;
	uv_spi_readwrite_sync(CONFIG_FT81X_SPI_CHANNEL, CONFIG_FT81X_SSEL, wb, rb, 8, READ32_LEN);
	FT81X_SRELEASE;
	uint32_t ret = ((uint32_t) rb[7] << 24) + ((uint32_t) rb[6] << 16) + ((uint32_t) rb[5] << 8) + rb[4];
	return ret;
}


#define ADDR_OFFSET		3
#define WRITESTR_BUFFER_LEN	64
static void writestr(const ft81x_reg_e address,
		const char *src, char *dest, const uint16_t len) {
	uint32_t addr = (unsigned int) address;
	uint32_t written = 0;
	// wrap the writing to multiple blocks, to save RAM memory from stack
	while (written < len) {
		// exception: If co-processor buffer is written, check that we dont overflow it
		if (addr >= MEMMAP_RAM_CMD_END) {
			addr -= MEMMAP_RAM_CMD_END - MEMMAP_RAM_CMD_BEGIN;
		}
		uint32_t l = uv_mini(WRITESTR_BUFFER_LEN, len - written);
		spi_data_t wb[l + ADDR_OFFSET];
		wb[0] = FT81X_PREFIX_WRITE | ((addr >> 16) & 0x3F);
		wb[1] = (addr >> 8) & 0xFF;
		wb[2] = (addr) & 0xFF;
		for (uint16_t i = 0; i < l; i++) {
			wb[i + ADDR_OFFSET] = src[written + i];
		}
		if (dest == NULL) {
			FT81X_SSELECT;
			uv_spi_write_sync(CONFIG_FT81X_SPI_CHANNEL,
					CONFIG_FT81X_SSEL, wb, 8, l + ADDR_OFFSET);
			FT81X_SRELEASE;
		}
		else {
			FT81X_SSELECT;
			uv_spi_readwrite_sync(CONFIG_FT81X_SPI_CHANNEL,
					CONFIG_FT81X_SSEL, wb, wb, 8, l + ADDR_OFFSET);
			FT81X_SRELEASE;
			for (uint16_t i = 0; i < l; i++) {
				dest[written + i] = wb[i + ADDR_OFFSET];
			}
		}

		addr += l;
		written += l;
	}

}


static inline void writedl(uint32_t data) {
	DEBUG("index: %u, writedl: 0x%x 0x%x\n", (unsigned int) this->dl_index,
			(unsigned int) data >> 24, (unsigned int) data & ~(0xFFFF << 24));
	write32(MEMMAP_RAM_DL_BEGIN + this->dl_index, data);
	this->dl_index += 4;
}

static void write8(const ft81x_reg_e address, uint8_t value) {
	spi_data_t wb[WRITE8_LEN] = {};
	wb[0] = FT81X_PREFIX_WRITE | ((address >> 16) & 0x3F);
	wb[1] = (address >> 8) & 0xFF;
	wb[2] = (address) & 0xFF;
	wb[3] = value;
	FT81X_SSELECT;
	uv_spi_write_sync(CONFIG_FT81X_SPI_CHANNEL, CONFIG_FT81X_SSEL, wb, 8, WRITE8_LEN);
	FT81X_SRELEASE;
}



static void write16(const ft81x_reg_e address, uint16_t value) {
	spi_data_t wb[WRITE16_LEN] = {};
	wb[0] = FT81X_PREFIX_WRITE | ((address >> 16) & 0x3F);
	wb[1] = (address >> 8) & 0xFF;
	wb[2] = (address) & 0xFF;
	wb[3] = value & 0xFF;
	wb[4] = (value >> 8) & 0xFF;
	FT81X_SSELECT;
	uv_spi_write_sync(CONFIG_FT81X_SPI_CHANNEL, CONFIG_FT81X_SSEL, wb, 8, WRITE16_LEN);
	FT81X_SRELEASE;
}



static void write32(const ft81x_reg_e address, uint32_t value) {
	spi_data_t wb[WRITE32_LEN] = {};
	wb[0] = FT81X_PREFIX_WRITE | ((address >> 16) & 0x3F);
	wb[1] = (address >> 8) & 0xFF;
	wb[2] = (address) & 0xFF;
	wb[3] = value & 0xFF;
	wb[4] = (value >> 8) & 0xFF;
	wb[5] = (value >> 16) & 0xFF;
	wb[6] = (value >> 24) & 0xFF;
	FT81X_SSELECT;
	uv_spi_write_sync(CONFIG_FT81X_SPI_CHANNEL, CONFIG_FT81X_SSEL, wb, 8, WRITE32_LEN);
	FT81X_SRELEASE;
}



static void writehostcmd(const ft81x_hostcmds_e hostcmd, uint8_t parameter) {
	spi_data_t wb[3] = {};
	wb[0] = hostcmd;
	wb[1] = parameter;
	wb[2] = 0;
	FT81X_SSELECT;
	uv_spi_write_sync(CONFIG_FT81X_SPI_CHANNEL, CONFIG_FT81X_SSEL, wb, 8, 3);
	FT81X_SRELEASE;
}



static void set_color(color_t c) {
	if (uv_ui_get_color_mode() == COLOR_MODE_GRAYSCALE) {
		c = uv_uic_grayscale(c);
	}
	if ((!this->color_init) ||
			(((color_st*) &c)->a != this->color.a)) {
		DEBUG("set alpha\n");
		writedl(COLOR_A(((color_st*) &c)->a));
		this->color.a = ((color_st*) &c)->a;
	}
	if ((!this->color_init) ||
			(*((color_t*) &this->color) != c)) {
		DEBUG("set color\n");
		writedl(COLOR_RGB(((color_st*) &c)->r, ((color_st*) &c)->g, ((color_st*) &c)->b));
		*((color_t*) &this->color) = c;
		this->color_init = true;
	}
}



static void set_begin(uint8_t begin_type) {
	// set the begin type to whatever is active right now
	if ((begin_type <= BEGIN_RECTS) && (begin_type != this->begin_type)) {
		DEBUG("set begin\n");
		writedl(BEGIN(begin_type));
		this->begin_type = begin_type;
	}
}

static void set_end(void) {
	if (this->begin_type < 0xFF) {
		DEBUG("set end\n");
		writedl(END());
		this->begin_type = 0xFF;
	}
}



static void set_point_size(uint16_t diameter) {
	// maximum point size is 1023
	if (diameter > ((0x1FFF * 2) / 16)) {
		diameter = 0x1FFF * 2 / 16;
	}
	if (this->point_diameter != diameter) {
		DEBUG("set point diameter\n");
		writedl(POINT_SIZE(diameter * 16 / 2));
		this->point_diameter = diameter;
	}
}


static void set_line_diameter(const uint16_t diameter) {
	if (this->line_width != diameter) {
		DEBUG("set line diameter\n");
		if (diameter == 0) {
			writedl(LINE_WIDTH(16));
		}
		else {
			writedl(LINE_WIDTH(diameter * 16));
		}
		this->line_width = diameter;
	}
}

static void set_font(const uint8_t font) {
	if (this->font != font) {
		DEBUG("Setting bitmap handle (font)\n");
		writedl(BITMAP_HANDLE(font));
	}
}


static void set_cell(const uint8_t cell) {
	if (this->cell != cell) {
		DEBUG("Setting cell\n");
		writedl(CELL(cell));
	}
}

/// @brief: Waits until co-processor has processed all transactions
// Maximum time to wait for the co-processor before it is considered to be stuck
#define CMD_WAIT_TIMEOUT_MS		2000

// Resets the co-processor and empties its command FIFO
static void cmd_recover(void) {
	write8(REG_CPURESET, 1);
	this->cmdwriteaddr = 0;
	write16(REG_CMD_READ, 0);
	write16(REG_CMD_WRITE, 0);
	write8(REG_CPURESET, 0);
}

static bool cmd_wait(void) {
	bool ret = true;
	TickType_t start = xTaskGetTickCount();
	// co-processor might modify the begin type, thus set it to undefined
	this->begin_type = 0xFF;
	uint16_t cmdread = read16(REG_CMD_READ);
	uint16_t cmdwrite = read16(REG_CMD_WRITE);

	while (cmdread != cmdwrite) {
		if (cmdread == 0xFFF ||
				(xTaskGetTickCount() - start) > pdMS_TO_TICKS(CMD_WAIT_TIMEOUT_MS)) {
			// fault, or the co-processor is stuck, e.g. waiting for more data for
			// a truncated image. Recover from it and return error code
			cmd_recover();
			ret = false;
			break;
		}
		cmdread = read16(REG_CMD_READ);
		cmdwrite = read16(REG_CMD_WRITE);
		uv_rtos_task_yield();
	}
	return ret;
}

static void cmd_romfont(uint8_t bitmap_handle, uint8_t font_number) {
	// set the RAMDL offset where co-processor writes the DL entries
	write16(REG_CMD_DL, this->dl_index);

	DEBUG("Loading ROM font %u to bitmap handle %u\n",
			font_number, bitmap_handle);
	// create rom font structure, based on communication manual data
	uint32_t cmd[3];
	cmd[0] = CMD_ROMFONT;
	cmd[1] = bitmap_handle;
	cmd[2] = font_number;
	writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr,
			(const char*) cmd, NULL, sizeof(cmd));

	// increase cmdwriteaddr by the length of this command
	this->cmdwriteaddr = (this->cmdwriteaddr + sizeof(cmd)) % RAMCMD_SIZE;

	write16(REG_CMD_WRITE, this->cmdwriteaddr);

	// last thing is to wait for the co-processor to finish
	// and update current dl_index
	cmd_wait();
	this->dl_index = read16(REG_CMD_DL);
}


// Registers a custom font metric block (already written to RAM_G at
// *metric_addr*) on the given bitmap handle. *firstchar* is the character code
// of the first glyph cell in the bitmap.
static void cmd_setfont2(uint8_t bitmap_handle, uint32_t metric_addr,
		uint8_t firstchar) {
	write16(REG_CMD_DL, this->dl_index);

	uint32_t cmd[4];
	cmd[0] = CMD_SETFONT2;
	cmd[1] = bitmap_handle;
	cmd[2] = metric_addr;
	cmd[3] = firstchar;
	writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr,
			(const char*) cmd, NULL, sizeof(cmd));
	this->cmdwriteaddr = (this->cmdwriteaddr + sizeof(cmd)) % RAMCMD_SIZE;

	write16(REG_CMD_WRITE, this->cmdwriteaddr);

	cmd_wait();
	this->dl_index = read16(REG_CMD_DL);
}


static void draw_line(char *str, ui_font_st *font,
		int16_t x, int16_t y, ui_align_e align, color_t color, uint16_t len) {
	set_color(color);

	// Custom (RAM_G) fonts need their bitmap handle pointed at the glyph atlas
	// every frame: CMD_SETFONT2 only sets the char-width metrics, not
	// BITMAP_SOURCE/LAYOUT/SIZE, and handle state does not survive a DL swap
	// (ROM fonts persist only because handles default to ROM in hardware).
	// Emit these into the DL before CMD_TEXT, which then draws CELL(code) from
	// this source. Font dimensions are always < 512/1024 so no _H commands.
	if (font->custom_glyph_addr != 0) {
		writedl(BITMAP_HANDLE(font->handle));
		writedl(BITMAP_SOURCE(font->custom_glyph_addr));
		writedl(BITMAP_LAYOUT(BITMAP_FORMAT_L4, font->custom_stride,
				font->char_height));
		writedl(BITMAP_SIZE(BITMAP_SIZE_FILTER_NEAREST, BITMAP_SIZE_WRAP_BORDER,
				BITMAP_SIZE_WRAP_BORDER, font->custom_width, font->char_height));
	}

	// set the RAMDL offset where co-processor writes the DL entries
	write16(REG_CMD_DL, this->dl_index);

	// write header information as a bulk transfer
	// FT81X automatically wraps continuous writes to RAM_CMD ring buffer space
	DEBUG("CMD_TEXT: (%i, %i), font %i\n", x, y, font->handle);
	uint16_t buf[DRAW_LINE_BUF_LEN];
	*((uint32_t*) &buf[0]) = CMD_TEXT;
	buf[2] = x;
	buf[3] = y;
	buf[4] = font->handle;
	buf[5] = align;
	writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr,
			(const char*) buf, NULL, DRAW_LINE_BUF_LEN * 2);
	this->cmdwriteaddr = (this->cmdwriteaddr + DRAW_LINE_BUF_LEN * 2) % RAMCMD_SIZE;

	// Translate the UTF-8 line into single-byte font glyph codes (ASCII passes
	// through, ä ö å etc. map to their low glyph slots) so the codes match the
	// font's glyph table, and stream the result to RAM_CMD a chunk at a time.
	// Using a small fixed chunk buffer keeps the stack footprint constant and
	// independent of the line length.
	// ROM fonts (custom_metric_addr == 0) lack ä ö å, so fall back to ASCII.
	bool nordic = (font->custom_metric_addr != 0);
	const char *src_ptr = str;
	const char *src_end = str + len;
	while (src_ptr < src_end) {
		char glyphs[DRAW_LINE_GLYPH_CHUNK];
		uint16_t n = 0;
		// fill one chunk, consuming whole UTF-8 codepoints at a time. The line
		// boundary (len) sits on a '\n'/'\0', i.e. a codepoint boundary, so a
		// multi-byte sequence is never split across src_end.
		while ((src_ptr < src_end) && (n < sizeof(glyphs))) {
			uint32_t cp = uv_ui_utf8_next(&src_ptr);
			glyphs[n] = (char) uv_ui_codepoint_glyph(cp, nordic);
			n++;
		}
		writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr, glyphs, NULL, n);
		this->cmdwriteaddr = (this->cmdwriteaddr + n) % RAMCMD_SIZE;
	}

	// write null termination marks until cmdwriteaddr is in world boundary
	uint8_t nul = 4 - (this->cmdwriteaddr % 4);
	write32(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr, 0);
	this->cmdwriteaddr = (this->cmdwriteaddr + nul) % RAMCMD_SIZE;

	write16(REG_CMD_WRITE, this->cmdwriteaddr);

	// last thing is to wait for the co-processor to finish
	// and update current dl_index
	cmd_wait();
	this->dl_index = read16(REG_CMD_DL);

}




/* PUBLIC FUNCTIONS */



/// @brief: Returns true if the chip doesn't have the configuration given to it,
/// i.e. it has been reset or it doesn't answer.
static bool ft81x_is_lost(void) {
	bool ret = true;
	// read multiple times, a single disturbed read is not a reason to reset
	for (uint8_t i = 0; i < 3u; i++) {
		if (read8(REG_PCLK) == FT81X_PCLK_DIV) {
			ret = false;
			break;
		}
		else {
		}
	}
	return ret;
}


void uv_ui_dlswap_impl(void) {
	bool lost = (!recovering) && (recover_req || ft81x_is_lost());

	writedl(DISPLAY());
	write8(REG_DLSWAP, 0x2);
	DEBUG("ramdl index: 0x%x\n", (unsigned int) this->dl_index);
	if (this->dl_index_max < this->dl_index) {
		this->dl_index_max = this->dl_index;
	}
	this->dl_index = 0;
	init_values();
	DEBUG("\n\ndlswap\n\n");
	TickType_t start = xTaskGetTickCount();
	// wait until the dlswap register reads as 0.
	// It is safe to write to RAMDL after it.
	while ((!lost) && (read8(REG_DLSWAP) != 0)) {
		if ((xTaskGetTickCount() - start) > pdMS_TO_TICKS(DLSWAP_TIMEOUT_MS)) {
			lost = true;
		}
		else {
			uv_rtos_task_yield();
		}
	}
	if (lost && !recovering) {
		ft81x_recover();
	}
	else {
	}
	// set the vertex format to pixel precision
	writedl(VERTEX_FORMAT(0));
}



void uv_ui_set_backlight(uint8_t percent) {
	if (percent > 100) {
		percent = 100;
	}
	else if (percent < 10) {
		percent = 10;
	}
	else {

	}
	write8(REG_PWM_DUTY,
#if CONFIG_FT81X_BACKLIGHT_INVERT
			128 - (uint32_t) percent * 128 / 100);
#else
			(uint32_t) (percent) * 128 / 100);
#endif
	this->backlight = percent;
}



uint8_t uv_ui_get_backlight(void) {
	return this->backlight;
}



void uv_ui_clear_impl(color_t c) {
	if ((!this->clear_color_init) ||
			(((color_st*) &c)->a != this->clear_color.a)) {
		DEBUG("set clear alpha\n");
		writedl(CLEAR_COLOR_A(((color_st*) &c)->a));
		this->clear_color.a = ((color_st*) &c)->a;
	}
	if ((!this->clear_color_init) ||
			(*((color_t*) &this->clear_color) != c)) {
		DEBUG("set clear color\n");
		writedl(CLEAR_COLOR_RGB(((color_st*) &c)->r, ((color_st*) &c)->g, ((color_st*) &c)->b));
		*((color_t*) &this->clear_color) = c;
		this->clear_color_init = true;
	}
	DEBUG("clear\n");
	writedl(CLEAR(1, 1, 1));
}



uint32_t uv_ft81x_get_ramdl_usage(void) {
	return this->dl_index_max;
}




// Dynamic bitmap memory allocator state.
// Each allocation in FT81X RAM is: [uint32_t data_size][uint32_t owner_ptr][pixel data...]
#define FT81X_ALLOC_HEADER_SIZE		8
static uint32_t ft81x_alloc_next = 0;


// default weak hook: projects override this to install custom fonts
__attribute__((weak)) void uv_ui_load_custom_fonts(void) {
}


// bytes streamed from external memory to RAM_G per chunk
// (kept small, as a font can be loaded from deep in the UI when recovering)
#define FONT_LOAD_CHUNK		128

#if CONFIG_UI_REMOTE
/// @brief: Answers a mirroring sink's request for an image, by reading the file
/// it was loaded from straight out of external memory.
///
/// Called on the UI task at a frame boundary, which is what keeps these reads
/// off the display's own bus while it is being drawn to.
static uint32_t ft81x_asset_size(uint8_t kind, const char *name) {
	uint32_t ret = 0;
	uv_fd_st fd;
	if ((kind == UV_UI_REMOTE_ASSET_KIND_BITMAP) && (media_exmem != NULL) &&
			(name != NULL) && uv_exmem_find(media_exmem, (char*) name, &fd)) {
		ret = fd.file_size;
	}
	else {
	}
	return ret;
}


static uint32_t ft81x_asset_read(uint8_t kind, const char *name,
		uint32_t offset, void *dest, uint32_t len) {
	uint32_t ret = 0;
	uv_fd_st fd;
	if ((kind == UV_UI_REMOTE_ASSET_KIND_BITMAP) && (media_exmem != NULL) &&
			(name != NULL) && uv_exmem_find(media_exmem, (char*) name, &fd)) {
		ret = uv_exmem_read_fd(media_exmem, &fd, dest, len, offset);
	}
	else {
	}
	return ret;
}
#endif


bool uv_ft81x_font_widths(uint8_t ui_font_index, uint8_t *dest) {
	bool ret = false;
	if ((ui_font_index < UI_MAX_FONT_COUNT) && (dest != NULL)) {
		// A font's metric block opens with one width byte per character. For a
		// custom font that block sits in RAM_G where load_custom_font() put it;
		// otherwise it is the ROM font's, at the fixed metrics table.
		uint32_t addr = ui_fonts[ui_font_index].custom_metric_addr;
		if (addr == 0) {
			addr = FONT_METRICS_BASE_ADDR +
					(10u + ui_font_index) * FONT_METRICS_FONT_LEN;
		}
		else {
		}
		// read32 is all the chip offers, so 128 bytes is 32 reads - done once
		// per font when a sink asks for it, not per frame
		for (uint8_t i = 0; i < 32u; i++) {
			uint32_t w = read32(addr + ((uint32_t) i * 4u));
			dest[(i * 4u) + 0u] = (uint8_t) (w & 0xFFu);
			dest[(i * 4u) + 1u] = (uint8_t) ((w >> 8) & 0xFFu);
			dest[(i * 4u) + 2u] = (uint8_t) ((w >> 16) & 0xFFu);
			dest[(i * 4u) + 3u] = (uint8_t) ((w >> 24) & 0xFFu);
		}
		ret = true;
	}
	else {
	}
	return ret;
}


bool uv_ft81x_load_custom_font(uint8_t ui_font_index, uv_w25q128_st *exmem,
		const char *filename) {
	bool ret = false;
	uv_fd_st fd;
	uv_ft81x_font_header_st hdr;

	// locate the font file and read & validate its header. Any failure here
	// leaves the ROM font in place (graceful fallback, Nordic letters absent).
	if ((ui_font_index < UI_MAX_FONT_COUNT) && (exmem != NULL) &&
			(filename != NULL) &&
			uv_exmem_find(exmem, (char*) filename, &fd) &&
			(uv_exmem_read_fd(exmem, &fd, &hdr, sizeof(hdr), 0) == sizeof(hdr)) &&
			(memcmp(hdr.magic, UV_FT81X_FONT_MAGIC, 4) == 0) &&
			(hdr.version == UV_FT81X_FONT_VERSION) &&
			(hdr.stride > 0) && (hdr.height > 0)) {

		uint32_t glyphs_len = (uint32_t) hdr.stride * hdr.height * 128u;

		// reserve RAM_G ahead of any media bitmaps (this runs during display
		// init, before the app loads media). Keep everything 4-byte aligned.
		uint32_t glyph_addr = (ft81x_alloc_next + 3u) & ~3u;

		// stream the glyph bitmap from external memory into RAM_G in chunks so
		// we never need a large RAM buffer for the whole font
		uint8_t buf[FONT_LOAD_CHUNK];
		uint32_t file_off = sizeof(hdr) + 128u;	// header + width table
		uint32_t done = 0;
		bool ok = true;
		while ((done < glyphs_len) && ok) {
			uint32_t want = uv_mini(FONT_LOAD_CHUNK, glyphs_len - done);
			uint32_t got = uv_exmem_read_fd(exmem, &fd, buf, want, file_off + done);
			if (got == 0) {
				ok = false;
			}
			else {
				writestr(MEMMAP_RAM_G_BEGIN + glyph_addr + done,
						(const char*) buf, NULL, got);
				done += got;
			}
		}

		if (ok) {
			// build the 148-byte metric block as 37 words so the uint32 fields
			// stay aligned: widths[128], format, stride, width, height, data ptr
			uint32_t metric[FONT_METRICS_FONT_LEN / 4];
			memset(metric, 0, sizeof(metric));
			// the per-character width table follows the header in the file
			if (uv_exmem_read_fd(exmem, &fd, metric, 128, sizeof(hdr)) == 128) {
				metric[32] = BITMAP_FORMAT_L4;
				metric[33] = hdr.stride;
				metric[34] = hdr.width;
				metric[35] = hdr.height;
				metric[36] = MEMMAP_RAM_G_BEGIN + glyph_addr;

				uint32_t metric_addr = (glyph_addr + glyphs_len + 3u) & ~3u;
				writestr(MEMMAP_RAM_G_BEGIN + metric_addr, (const char*) metric,
						NULL, FONT_METRICS_FONT_LEN);

				// advance the allocator so media bitmaps load after the font data
				ft81x_alloc_next = metric_addr + FONT_METRICS_FONT_LEN;

				// replace the ROM font on this handle with the custom font
				cmd_setfont2(ui_fonts[ui_font_index].handle,
						MEMMAP_RAM_G_BEGIN + metric_addr, 0);
				ui_fonts[ui_font_index].char_height = hdr.height;
				ui_fonts[ui_font_index].custom_metric_addr =
						MEMMAP_RAM_G_BEGIN + metric_addr;
				// CMD_SETFONT2 registers only the char-width metrics; remember
				// the glyph atlas geometry so draw_line can point the bitmap
				// handle's BITMAP_SOURCE/LAYOUT/SIZE at it every frame.
				ui_fonts[ui_font_index].custom_glyph_addr =
						MEMMAP_RAM_G_BEGIN + glyph_addr;
				ui_fonts[ui_font_index].custom_stride = hdr.stride;
				ui_fonts[ui_font_index].custom_width = hdr.width;
				ret = true;
			}
		}
	}
	return ret;
}


static void ft81x_cmd_memcpy(uint32_t dest, uint32_t src, uint32_t num) {
	uint32_t buffer[4];
	buffer[0] = CMD_MEMCPY;
	buffer[1] = dest;
	buffer[2] = src;
	buffer[3] = num;
	writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr,
			(const char *) buffer, NULL, 16);
	this->cmdwriteaddr = (this->cmdwriteaddr + 16) % RAMCMD_SIZE;
	write16(REG_CMD_WRITE, this->cmdwriteaddr);
	cmd_wait();
}


/// @brief: Removes the bitmap from the list of loaded bitmaps
static void media_unregister(const uv_uimedia_st *bitmap) {
	uint16_t count = 0;
	for (uint16_t i = 0; i < media_reg_count; i++) {
		if (media_reg[i].bitmap != bitmap) {
			media_reg[count] = media_reg[i];
			count++;
		}
		else {
		}
	}
	media_reg_count = count;
}


/// @brief: Returns true if the pointer read from RAM_G is one of the loaded
/// bitmaps. If it is not, RAM_G has lost its content and the pointer can't be used.
static bool media_is_registered(const uv_uimedia_st *bitmap) {
	bool ret = media_reg_overflow;
	for (uint16_t i = 0; i < media_reg_count; i++) {
		if (media_reg[i].bitmap == bitmap) {
			ret = true;
			break;
		}
		else {
		}
	}
	return ret;
}


/// @brief: Adds the bitmap to the list of loaded bitmaps
static void media_register(uv_uimedia_st *bitmap) {
	media_unregister(bitmap);
	if (media_reg_count < CONFIG_FT81X_MEDIA_MAXCOUNT) {
		media_reg[media_reg_count].bitmap = bitmap;
		media_reg[media_reg_count].filename = bitmap->filename;
		media_reg_count++;
	}
	else {
		media_reg_overflow = true;
		// the bitmap works, but it is not reloaded if the chip gets reset
		printf("FT81X: too many bitmaps, %s is not recoverable\n", bitmap->filename);
	}
}


/// @brief: Resets a chip that has stopped working or lost its configuration and
/// puts back everything that was in it. Called only from between two frames, on
/// the task that draws the UI.
static void ft81x_recover(void) {
	recovering = true;
	recover_req = false;
	uv_terminal_enable(TERMINAL_CAN);
	printf("FT81X stopped responding, restarting it\n");

	// RAM_G is cleared, fonts and bitmaps are loaded there from the start again
	ft81x_alloc_next = 0;
	if (ft81x_start()) {
		if (touch_mat_set) {
			uv_ui_touchscreen_set_transform_matrix(&touch_mat);
		}
		else {
		}

		// loading a bitmap adds it back to the list. It never gets ahead of
		// the index being read here.
		uint16_t count = media_reg_count;
		media_reg_count = 0;
		for (uint16_t i = 0; i < count; i++) {
			uv_uimedia_st *bitmap = media_reg[i].bitmap;
			const char *filename = media_reg[i].filename;
			if ((bitmap->filename == filename) &&
					(bitmap->type == UV_UIMEDIA_IMAGE)) {
				bool visible = bitmap->visible;
				(void) uv_uimedia_newbitmapexmem(bitmap, media_exmem, filename);
				bitmap->visible = visible;
			}
			else {
				// the memory is in other use, the bitmap doesn't exist anymore
			}
		}
		printf("FT81X restarted\n");
	}
	else {
		// tried again on the next frame
	}
	refresh_req = true;
	recovering = false;
}


#define LOAD_BUFFER_LEN		60
uint32_t uv_uimedia_newbitmapexmem(uv_uimedia_st *bitmap,
		uv_w25q128_st *exmem, const char *filename) {
	uint8_t cmd_header_len_bytes = 12;
	uint32_t buffer[LOAD_BUFFER_LEN / 4 + cmd_header_len_bytes / 4];
	uint32_t offset = 0;
	uv_fd_st fd;
	uint32_t size = 0;
	uint32_t header_addr = ft81x_alloc_next;
	uint32_t pixel_addr = header_addr + FT81X_ALLOC_HEADER_SIZE;

	// The bitmap keeps the name it was loaded from: it is what identifies it to
	// a mirroring sink, and the only way back to the file when one asks for the
	// image itself. Every caller passes a literal, so keeping the pointer is
	// enough - see uv_uimedia_st.
	bitmap->filename = filename;
	// The provider below needs the same external memory this load came from.
	// Every project loads all its media from one chip, so remembering the last
	// one is remembering the only one.
	media_exmem = exmem;

	bool found = uv_exmem_find(exmem, (char*) filename, &fd);

	// RAM_G overflow guard: media bitmaps are decoded upward from pixel_addr and
	// must stay below the media-download FIFO at the top of RAM_G. Custom fonts
	// occupy the bottom of RAM_G, so a media-heavy screen can exhaust the space.
	// If we are already at/over the FIFO there is no room at all, so refuse the
	// load here rather than letting the co-processor scribble over the FIFO.
	bool ram_full = (pixel_addr >= FT81X_MEDIAFIFO_ADDR);
	if (ram_full) {
		uv_terminal_enable(TERMINAL_CAN);
		printf("FT81X RAM_G full: cannot load %s (next addr 0x%x >= FIFO 0x%x)\n",
				filename, (unsigned) pixel_addr, (unsigned) FT81X_MEDIAFIFO_ADDR);
	}

	bitmap->addr = pixel_addr;
	bitmap->type = UV_UIMEDIA_IMAGE;
	bitmap->visible = true;

	// specify the bitmap format
	if (strstr(filename, ".jp" ) != NULL ||
			strstr(filename, ".JP") != NULL) {
		// color jpgs are in RGB565
		bitmap->format = BITMAP_FORMAT_RGB565;
	}
	else {
		// PNG image, check the color type from png format
		// This hard-coded thingie is PNG format dependent
		uv_exmem_read_fd(exmem, &fd, (void*) buffer, 26, 0);
		uint8_t bitdepth = ((uint8_t*) buffer)[24];
		uint8_t ctype = ((uint8_t*) buffer)[25];

		if (bitdepth != 8) {
			uv_terminal_enable(TERMINAL_CAN);
			printf("Error parsing PNG bitmap %s: Bit depth has to be 8, but was %u\n",
					filename, bitdepth);
		}
		if (ctype & 0x1) {
			// paletted image
			bitmap->format = BITMAP_FORMAT_PALETTED4444;
		}
		else if (ctype > 4) {
			// true color with alpha
			bitmap->format = BITMAP_FORMAT_ARGB4;
		}
		else {
			// true color without alpha
			bitmap->format = BITMAP_FORMAT_RGB565;
		}
	}


	// CONFIG_FT81X_MEDIA_MAXSIZE specifies the maximum media size available
	if (found && !ram_full && fd.file_size <= CONFIG_FT81X_MEDIA_MAXSIZE) {
		// set the RAMDL offset where co-processor writes the DL entries
		write16(REG_CMD_DL, this->dl_index);

		// setup a mediafifo
		buffer[0] = CMD_MEDIAFIFO;
		buffer[1] = FT81X_MEDIAFIFO_ADDR;
		buffer[2] = CONFIG_FT81X_MEDIA_MAXSIZE;
		writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr, (const char*) buffer, NULL, 12);
		this->cmdwriteaddr = (this->cmdwriteaddr + 12) % RAMCMD_SIZE;
		// start the co-processor
		write16(REG_CMD_WRITE, this->cmdwriteaddr);
		// wait for the co-processor to finish
		cmd_wait();
		write32(REG_MEDIAFIFO_WRITE, 0);
		write32(REG_MEDIAFIFO_READ, 0);

		// download the bitmap to mediafifo
		size = uv_exmem_read_fd(exmem, &fd,
				(void*) buffer, LOAD_BUFFER_LEN, offset);

		do {
			writestr(FT81X_MEDIAFIFO_ADDR + offset, (const char *) buffer, NULL, size);
			offset += size;
			size = uv_exmem_read_fd(exmem, &fd,
					buffer, LOAD_BUFFER_LEN, offset);
		}
		while (size != 0);

		// last, align memory to 4 bytes border
		if (offset % 4) {
			uint8_t stuff = 4 - (offset % 4);
			memset(buffer, 0, stuff);
			writestr(FT81X_MEDIAFIFO_ADDR + offset,
					(const char *) buffer, NULL, stuff);
			offset += stuff;
		}
		// update mediafifo write register
		write32(REG_MEDIAFIFO_WRITE, offset);

		// create bitmap structure, based on communication manual data
		buffer[0] = CMD_LOADIMAGE;
		buffer[1] = bitmap->addr;
		buffer[2] = OPT_NODL | OPT_MEDIAFIFO;
		uint32_t len = cmd_header_len_bytes;
		writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr, (const char*) buffer, NULL, len);
		this->cmdwriteaddr = (this->cmdwriteaddr + len) % RAMCMD_SIZE;

		// start the co-processor
		write16(REG_CMD_WRITE, this->cmdwriteaddr);
		// wait for the co-processor to finish
		// and update current dl_index
		bool nofaults = cmd_wait();

		// wait until mediafifo is empty. After a fault it never empties, thus
		// the fault should not be overwritten here.
		TickType_t start = xTaskGetTickCount();
		while (nofaults) {
			uint16_t read = read16(REG_MEDIAFIFO_READ);
			uint16_t write = read16(REG_MEDIAFIFO_WRITE);
			if (read == write) {
				break;
			}
			if ((xTaskGetTickCount() - start) > pdMS_TO_TICKS(CMD_WAIT_TIMEOUT_MS)) {
				cmd_recover();
				nofaults = false;
			}
			uv_rtos_task_yield();
		}

		if (nofaults) {

			// lastly check the size of the image and return that
			cmd_header_len_bytes = 16;
			memset((void*) buffer, 0, cmd_header_len_bytes);
			buffer[0] = CMD_GETPROPS;
			writestr(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr, (const char*) buffer,
					NULL, cmd_header_len_bytes);
			uint32_t x = this->cmdwriteaddr;
			// increase cmdwriteaddr by the length of this command
			this->cmdwriteaddr = (this->cmdwriteaddr + cmd_header_len_bytes) % RAMCMD_SIZE;

			// execute the command
			write16(REG_CMD_WRITE, this->cmdwriteaddr);
			// wait for the co-processor to finish
			cmd_wait();
			// now read the result from the previous cmdwriteaddr
			uint32_t ptr = read32(MEMMAP_RAM_CMD_BEGIN + ((x + 4) % RAMCMD_SIZE));
			bitmap->size = ptr - bitmap->addr;

			// size should be 4-byte aligned
			if (bitmap->size % 4) {
				bitmap->size += 4 - (bitmap->size % 4);
			}
			bitmap->width = read32(MEMMAP_RAM_CMD_BEGIN + ((x + 8) % RAMCMD_SIZE));
			bitmap->height = read32(MEMMAP_RAM_CMD_BEGIN + ((x + 12) % RAMCMD_SIZE));
			// for paletted images calculate the palette size
			if (bitmap->format >= BITMAP_FORMAT_PALETTED565) {
				bitmap->palette_size = (ptr - bitmap->addr) - (bitmap->width * bitmap->height);
			}
			else {
				bitmap->palette_size = 0;
			}

			// if any dimensions are null, something has happened and image loading failed
			if (!bitmap->width || !bitmap->height) {
				size = 0;
			}
			// the decode may have run past the media FIFO at the top of RAM_G,
			// corrupting it. Reject the bitmap and report it rather than drawing
			// a corrupted image (peak media + fonts exceed the RAM_G budget).
			else if ((bitmap->addr + bitmap->size) > FT81X_MEDIAFIFO_ADDR) {
				uv_terminal_enable(TERMINAL_CAN);
				printf("FT81X RAM_G overflow: %s at 0x%x size %u crosses FIFO 0x%x\n",
						filename, (unsigned) bitmap->addr, (unsigned) bitmap->size,
						(unsigned) FT81X_MEDIAFIFO_ADDR);
				size = 0;
			}
			else {
				size = bitmap->size;
			}
		}
		else {
			size = 0;
		}
	}
	else {
		size = 0;
	}

	if (size == 0) {
		// The bitmap failed to load. Report why and which file, since the
		// fallback below points the bitmap at RAM_G address 0 (which now holds
		// the first custom-font glyph atlas), so a bad/missing media file shows
		// up on screen as a garbled 40x40 image.
		uv_terminal_enable(TERMINAL_CAN);
		printf("FT81X media load FAILED: %s (%s)\n", filename,
				(!found) ? "not found on exmem" :
				ram_full ? "RAM_G full" :
				(fd.file_size > CONFIG_FT81X_MEDIA_MAXSIZE) ? "file too large" :
				"decode failed / corrupt");
		// error occurred, specify the settings for bitmap
		// data which wont cause anything unexpected
		bitmap->addr = 0;
		bitmap->width = 40;
		bitmap->height = 40;
		bitmap->size = bitmap->width * bitmap->height * 2;
		if (bitmap->size % 4) {
			bitmap->size += 4 - (bitmap->size % 4);
		}
		bitmap->format = BITMAP_FORMAT_RGB565;
		bitmap->palette_size = 0;
	}
	else {
		// write allocation header to FT81X RAM: [data_size][owner_ptr]
		uint32_t hdr[2];
		hdr[0] = bitmap->size;
		hdr[1] = (uint32_t)(uintptr_t) bitmap;
		writestr(header_addr, (const char *) hdr, NULL, FT81X_ALLOC_HEADER_SIZE);
		ft81x_alloc_next = header_addr + FT81X_ALLOC_HEADER_SIZE + bitmap->size;
		media_register(bitmap);
	}

	return size;
}


void uv_uimedia_free(uv_uimedia_st *bitmap) {
#if CONFIG_UI_REMOTE
	// the image is about to stop existing, so abandon any transfer of it; the
	// sink asks again if it ever sees it drawn again
	uv_ui_remote_asset_cancel(UV_UI_REMOTE_ASSET_KIND_BITMAP,
			uv_ui_remote_bitmap_id(bitmap));
#endif
	media_unregister(bitmap);
	if (bitmap->addr < FT81X_ALLOC_HEADER_SIZE) {
		memset(bitmap, 0, sizeof(*bitmap));
	}
	else {
		uint32_t header_addr = bitmap->addr - FT81X_ALLOC_HEADER_SIZE;
		uint32_t data_size = read32(header_addr);
		uint32_t block_size = FT81X_ALLOC_HEADER_SIZE + data_size;
		uint32_t src = header_addr + block_size;

		// compact: move each block in chunks no larger than block_size
		// to avoid overlapping memcpy regions, since ft81x_cmd_memcpy
		// does not support overlap. The gap between dest and cur is
		// always block_size, so chunks of that size never overlap.
		uint32_t dest = header_addr;
		uint32_t cur = src;
		while (cur < ft81x_alloc_next) {
			uint32_t cur_size = read32(cur);
			uint32_t owner = read32(cur + 4);
			uv_uimedia_st *owner_bmp = (uv_uimedia_st *)(uintptr_t) owner;
			uint32_t cur_block_size = FT81X_ALLOC_HEADER_SIZE + cur_size;
			if (!media_is_registered(owner_bmp) ||
					(cur_block_size > (ft81x_alloc_next - cur))) {
				// the chip has been reset, everything is loaded again
				recover_req = true;
				break;
			}
			else {
			}

			uint32_t remaining = cur_block_size;
			uint32_t chunk_dest = dest;
			uint32_t chunk_src = cur;
			while (remaining > 0) {
				uint32_t chunk = (remaining < block_size) ? remaining : block_size;
				ft81x_cmd_memcpy(chunk_dest, chunk_src, chunk);
				chunk_dest += chunk;
				chunk_src += chunk;
				remaining -= chunk;
			}

			owner_bmp->addr = dest + FT81X_ALLOC_HEADER_SIZE;

			cur += cur_block_size;
			dest += cur_block_size;
		}
		ft81x_alloc_next -= block_size;

		memset(bitmap, 0, sizeof(*bitmap));
	}
}

void uv_ui_draw_bitmap_ext_impl(uv_uimedia_st *bitmap, int16_t x, int16_t y,
		int16_t w, int16_t h, uint32_t wrap, color_t c) {

	if (bitmap->visible &&
			uv_ui_is_visible(x, y, bitmap->width, bitmap->height)) {
		// set the blend color
		set_color(c);

		// ARGB4 and RGB565 images take 2 bytes per pixel, paletted images take 1 byte per pixel
		uint32_t linestride = (bitmap->format >= BITMAP_FORMAT_PALETTED565) ?
				bitmap->width : bitmap->width * 2;
		uint32_t source = bitmap->addr;
		if (bitmap->format == BITMAP_FORMAT_PALETTED4444 ||
				bitmap->format == BITMAP_FORMAT_PALETTED565 ||
				bitmap->format == BITMAP_FORMAT_PALETTED8) {
			writedl(PALETTE_SOURCE(bitmap->addr));
			source = bitmap->addr + bitmap->palette_size;
		}
		writedl(BITMAP_SOURCE(source));
		writedl(BITMAP_LAYOUT(bitmap->format, linestride, bitmap->height));
		if ((linestride >= 1024) ||
				(bitmap->height >= 512)) {
			writedl(BITMAP_LAYOUT_H(linestride / 1024, bitmap->height / 512));
		}
		writedl(BITMAP_SIZE(BITMAP_SIZE_FILTER_NEAREST, wrap,
				wrap, w, h));
		if ((w >= 512) || (h >= 512)) {
			writedl(BITMAP_SIZE_H(w / 512, h / 512));
		}
		set_begin(BEGIN_BITMAPS);
		vertex2f_st v;
		v.sx = x;
		v.sy = y;
		writedl(VERTEX2F(v.ux, v.uy));
	}
}




void uv_ui_draw_point_impl(int16_t x, int16_t y, color_t color, uint16_t diameter) {
	if (uv_ui_is_visible(x - diameter / 2, y - diameter / 2, diameter, diameter)) {
		set_color(color);
		set_begin(BEGIN_POINTS);
		set_point_size(diameter);
		DEBUG("drawing point\n");
		volatile vertex2f_st v;
		v.sx = x;
		v.sy = y;
		writedl(VERTEX2F(v.ux, v.uy));
	}
}


void uv_ui_draw_rrect_impl(const int16_t x, const int16_t y,
		const uint16_t width, const uint16_t height,
		const uint16_t radius, const color_t color) {
	if (uv_ui_is_visible(x, y, width, height)) {
		set_color(color);
		set_begin(BEGIN_RECTS);
		set_line_diameter(radius);
		DEBUG("Drawing rectangle\n");
		volatile vertex2f_st v;
		v.sx = x + radius;
		v.sy = y + radius;
		writedl(VERTEX2F(v.ux, v.uy));
		v.sx = x + width - radius;
		v.sy = y + height - radius;
		if (v.sx <= x + radius) {
			v.sx = x + radius;
		}
		if (v.sy <= y + radius) {
			v.sy = y + radius;
		}
		writedl(VERTEX2F(v.ux, v.uy));
	}
}


void uv_ui_draw_line_impl(const int16_t start_x, const int16_t start_y,
		const int16_t end_x, const int16_t end_y,
		const uint16_t width, const color_t color) {
	if (uv_ui_is_visible(start_x, start_y, end_x, end_y)) {
		set_color(color);
		set_begin(BEGIN_LINES);
		set_line_diameter(width);
		DEBUG("Drawing line\n");
		vertex2f_st v;
		v.sx = start_x;
		v.sy = start_y;
		writedl(VERTEX2F(v.ux, v.uy));
		v.sx = end_x;
		v.sy = end_y;
		writedl(VERTEX2F(v.ux, v.uy));
	}
}



void uv_ui_draw_linestrip_impl(const uv_ui_linestrip_point_st *points,
		const uint16_t point_count, const uint16_t line_width, const color_t color,
		const uv_ui_strip_type_e type) {
	set_color(color);
	set_begin(BEGIN_LINE_STRIP + type);
	set_line_diameter(line_width);
	DEBUG("Drawing line strip\n");
	for (uint16_t i = 0; i < point_count; i++) {
		const uv_ui_linestrip_point_st *p = &points[i];
		vertex2f_st v;
		v.sx = p->x;
		v.sy = p->y;
		writedl(VERTEX2F(v.ux, v.uy));
	}
	set_end();

}



void uv_ui_draw_polygon_impl(const uv_ui_linestrip_point_st *points,
		const uint16_t point_count, const color_t color) {
	if (point_count >= 3) {
		// Filled polygon via the stencil buffer (even-odd rule), as recommended
		// in the FT81X programming guide: render the closed outline into the
		// stencil with INVERT and color writes masked off, then paint the
		// polygon's bounding rectangle only where the stencil bit is set.
		int16_t minx = points[0].x;
		int16_t maxx = points[0].x;
		int16_t miny = points[0].y;
		int16_t maxy = points[0].y;
		for (uint16_t i = 1; i < point_count; i++) {
			minx = MIN(minx, points[i].x);
			maxx = MAX(maxx, points[i].x);
			miny = MIN(miny, points[i].y);
			maxy = MAX(maxy, points[i].y);
		}

		set_end();
		// clear the stencil scratch (honors the active scissor) and render the
		// closed outline into it, toggling the stencil bit on every coverage
		writedl(CLEAR_STENCIL(0));
		writedl(CLEAR(0, 1, 0));
		writedl(COLOR_MASK(0, 0, 0, 0));
		writedl(STENCIL_OP(STENCIL_OP_KEEP, STENCIL_OP_INVERT));
		writedl(STENCIL_FUNC(STENCIL_FUNC_ALWAYS, 0, 0xFF));
		set_begin(BEGIN_EDGE_STRIP_B);
		for (uint16_t i = 0; i < point_count; i++) {
			vertex2f_st v;
			v.sx = points[i].x;
			v.sy = points[i].y;
			writedl(VERTEX2F(v.ux, v.uy));
		}
		// close the outline back to the first point
		vertex2f_st vc;
		vc.sx = points[0].x;
		vc.sy = points[0].y;
		writedl(VERTEX2F(vc.ux, vc.uy));
		set_end();

		// paint the bounding rectangle where the stencil bit is set
		writedl(COLOR_MASK(1, 1, 1, 1));
		writedl(STENCIL_FUNC(STENCIL_FUNC_NOTEQUAL, 0, 0xFF));
		set_color(color);
		set_begin(BEGIN_RECTS);
		vertex2f_st vmin;
		vmin.sx = minx;
		vmin.sy = miny;
		writedl(VERTEX2F(vmin.ux, vmin.uy));
		vertex2f_st vmax;
		vmax.sx = maxx;
		vmax.sy = maxy;
		writedl(VERTEX2F(vmax.ux, vmax.uy));
		set_end();

		// restore the default stencil state for following draws
		writedl(STENCIL_FUNC(STENCIL_FUNC_ALWAYS, 0, 0xFF));
		writedl(STENCIL_OP(STENCIL_OP_KEEP, STENCIL_OP_KEEP));
	}
}



void uv_ui_touchscreen_calibrate(ui_transfmat_st *transform_matrix) {
	DEBUG("Starting the screen calibration\n");

	uv_ui_dlswap_impl();
	uv_ui_set_mask_impl(0, 0, LCD_W_PX, LCD_H_PX);
	uv_ui_clear_impl(C(0xFF002040));
	uv_ui_draw_string_impl("Calibrate the touchscreen\n"
			"by touching the flashing points",
			&font28,
			LCD_WPPT(500),
			LCD_HPPT(100),
			UI_ALIGN_CENTER_TOP,
			C(0xFFFFFFFF));
	write16(REG_CMD_DL, this->dl_index);

	while (true) {
		// wait until the screen is not pressed
		while (uv_ui_get_touch_impl(NULL, NULL));

		write32(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr, CMD_CALIBRATE);
		this->cmdwriteaddr += 8;
		if (this->cmdwriteaddr >= 4096) {
			this->cmdwriteaddr %= 4096;
		}
		write16(REG_CMD_WRITE, this->cmdwriteaddr);

		uint16_t cmdread = read16(REG_CMD_READ);
		while (cmdread != this->cmdwriteaddr) {
			uv_rtos_task_delay(1);
			cmdread = read16(REG_CMD_READ);
		}
		uint32_t result = read32(MEMMAP_RAM_CMD_BEGIN + this->cmdwriteaddr - 4);
		if (result != 0) {
			break;
		}
		else {
			DEBUG("Calibration failed. Retrying...\n");
		}
	}
	this->dl_index = read16(REG_CMD_DL);
	DEBUG("screen calibration done\n");
	uv_ui_dlswap_impl();
	uv_ui_clear_impl(CONFIG_FT81X_SCREEN_COLOR);
	uv_ui_dlswap_impl();

	if (transform_matrix) {
		transform_matrix->mat[0] = read32(REG_TOUCH_TRANSFORM_A);
		transform_matrix->mat[1] = read32(REG_TOUCH_TRANSFORM_B);
		transform_matrix->mat[2] = read32(REG_TOUCH_TRANSFORM_C);
		transform_matrix->mat[3] = read32(REG_TOUCH_TRANSFORM_D);
		transform_matrix->mat[4] = read32(REG_TOUCH_TRANSFORM_E);
		transform_matrix->mat[5] = read32(REG_TOUCH_TRANSFORM_F);
		touch_mat = *transform_matrix;
		touch_mat_set = true;
	}
}



void uv_ui_touchscreen_set_transform_matrix(ui_transfmat_st *transform_matrix) {
	if (transform_matrix != NULL) {
		touch_mat = *transform_matrix;
		touch_mat_set = true;
		write32(REG_TOUCH_TRANSFORM_A, transform_matrix->mat[0]);
		write32(REG_TOUCH_TRANSFORM_B, transform_matrix->mat[1]);
		write32(REG_TOUCH_TRANSFORM_C, transform_matrix->mat[2]);
		write32(REG_TOUCH_TRANSFORM_D, transform_matrix->mat[3]);
		write32(REG_TOUCH_TRANSFORM_E, transform_matrix->mat[4]);
		write32(REG_TOUCH_TRANSFORM_F, transform_matrix->mat[5]);
	}
}



bool uv_ui_get_touch_impl(int16_t *x, int16_t *y) {
	uint32_t t = read32(REG_TOUCH_SCREEN_XY);
	int16_t tx = t >> 16;
	int16_t ty = t & 0xFFFF;
	bool ret = (t == 0x80008000) ? false : true;
	if (ret) {
		if (x) {
			*x = tx;
		}
		if (y) {
			*y = ty;
		}
	}
	return ret;
}




int16_t uv_ui_get_string_width(char *str, ui_font_st *font) {
	int16_t ret = 0;
	if (str != NULL && font != NULL) {
		int16_t line_len = 0;
		// custom fonts keep their width table in RAM_G; ROM fonts use the
		// built-in metric table indexed by the font index
		uint32_t width_base = (font->custom_metric_addr != 0) ?
				font->custom_metric_addr :
				(FONT_METRICS_BASE_ADDR +
						(font->index - 16) * FONT_METRICS_FONT_LEN);
		const char *p = str;

		while (*p != '\0') {
			// decode UTF-8 and map to the font glyph code (ä ö å -> low slots)
			uint32_t cp = uv_ui_utf8_next(&p);
			// clear the calculated width on every new line character
			if (cp == '\n') {
				line_len = 0;
			}
			else {
				// ROM fonts lack the Nordic glyphs, so fall back to ASCII
				uint8_t glyph = uv_ui_codepoint_glyph(cp,
						font->custom_metric_addr != 0);
				// fetch the width of this glyph from FT81X
				int16_t w = read8(width_base +
						FONT_METRICS_CHAR_WIDTH_OFFSET + glyph);
				line_len += w;
			}
			if (line_len > ret) {
				ret = line_len;
			}
		}
	}
	return ret;
}



void uv_ui_draw_string_impl(char *str, ui_font_st *font,
		int16_t x, int16_t y, ui_align_e align, color_t color) {
	if (str != NULL && font != NULL) {
		char *str_ptr = str;
		int16_t len = 0;

		// find out the line count to adjust start y
		if ((align == UI_ALIGN_CENTER) ||
				(align == UI_ALIGN_LEFT_CENTER) ||
				(align == UI_ALIGN_RIGHT_CENTER)) {
			uint16_t line_count = 0;
			while (*str_ptr != '\0') {
				if (*str_ptr++ == '\n') {
					line_count++;
				}
			}
			y -= uv_ui_get_font_height(font) * line_count / 2;
			str_ptr = str;
		}

		while (true) {
			if (*str_ptr == '\0') {
				draw_line(str, font, x, y, align, color, len);
				break;
			}
			else if (*str_ptr == '\n') {
				draw_line(str, font, x, y, align, color, len);
				y += uv_ui_get_font_height(font);
				str = str_ptr + 1;
				len = -1;
			}
			else {

			}

			str_ptr++;
			len++;
		}
	}
}





void uv_ui_set_mask_impl(int16_t x, int16_t y, int16_t width, int16_t height) {
	if (x < 0) {
		width += x;
		x = 0;
	}
	else if (x > 2047) {
		x = 2047;
	}
	if (y < 0) {
		height += y;
		y = 0;
	}
	else if (y > 2047) {
		y = 2047;
	}
	if ((x != this->mask.x) || (y != this->mask.y)) {
		DEBUG("Setting scissor x: %u, y: %u\n", x, y);
		writedl(SCISSORS_XY(x , y));
		this->mask.x = x;
		this->mask.y = y;
	}
	LIMITS(width, 0, 2048);
	LIMITS(height, 0, 2048);
	if ((width != this->mask.width) || (height != this->mask.height)) {
		DEBUG("Setting scissor width: %u, height: %u\n", width, height);
		writedl(SCISSOR_SIZE(width, height));
		this->mask.width = width;
		this->mask.height = height;
	}
}



// Returns true if the hardware requestes the UI to refresh. On FT81X this happens
// when the chip had to be restarted
bool uv_ui_get_refresh_request(void) {
	bool ret = refresh_req;
	refresh_req = false;
	return ret;
}



#endif


#endif
