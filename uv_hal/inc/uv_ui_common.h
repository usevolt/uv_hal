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


#ifndef UV_UI_COMMON_H_
#define UV_UI_COMMON_H_

#include <uv_hal_config.h>
#include "uv_utilities.h"

#if CONFIG_UI


#include "ui/uv_uimedia.h"
#include "uv_spi.h"
#include "uv_w25q128.h"


/// @file: Defines the GUI drawing interface. These functions need to be implemented
/// on different targets



#if CONFIG_UI_OPENGL && CONFIG_UI_FT81X
#warning "Both CONFIG_UI_OPENGL and CONFIG_UI_FT81X defined.\
 This causes unnecessary memory consumption on embeded targets"
#endif


/// @brief: Wrapper for font data for UI library
typedef struct {
	uint16_t char_height;

#if CONFIG_UI_OPENGL
	// All glyphs of the font are packed into a single atlas texture, so a whole
	// string can be rendered with one texture bind and one draw call instead of a
	// per-glyph bind + draw. ft_char[] then holds each glyph's position within the
	// atlas rather than its own texture id.
	uint32_t atlas_tex;
	int16_t atlas_w;
	int16_t atlas_h;
	struct {
	    int16_t atlas_x;  // glyph's top-left position within the atlas (pixels)
	    int16_t atlas_y;
	    int16_t size_x;
	    int16_t size_y;
	    int16_t bearing_x;
	    int16_t bearing_y;
	    int16_t advance;
	} ft_char[128];
	// Each glyph's advance in whole display pixels, measured with the face at
	// the font's unscaled size. ft_char[] is measured for the window, which is
	// larger than the display once the window is scaled; the remote UI sends
	// these instead, so a mirrored simulator's text is laid out exactly as a
	// display-sized one's, whatever the size of its window.
	uint8_t display_advance[128];
#endif
#if CONFIG_FT81X
	// For FT81X:
	//
	// defines the font index. Index 26-34 are anti-aliased
	// fonts which are supported by this library
	uint8_t index;
	// handle defines the bitmap handle to be used for this font
	uint8_t handle;
	// RAM_G address of a custom font metric block installed via
	// uv_ft81x_load_custom_font(), or 0 when this font uses the built-in ROM
	// font. Character widths are read from here instead of ROM when nonzero.
	uint32_t custom_metric_addr;
	// RAM_G address of the custom font's L4 glyph atlas (0 for ROM fonts).
	// CMD_SETFONT2 only registers the char-width metrics; the bitmap handle's
	// BITMAP_SOURCE/LAYOUT/SIZE must be set from these fields before drawing.
	uint32_t custom_glyph_addr;
	uint16_t custom_stride;		// bytes per glyph row (L4)
	uint16_t custom_width;		// glyph cell width in pixels
#endif
} ui_font_st;
typedef ui_font_st uv_font_st;



/// @brief: FT81x library supports only anti-aliased fonts with index 26 - 34
#define UI_MAX_FONT_COUNT				9
extern ui_font_st ui_fonts[UI_MAX_FONT_COUNT];
// Monospace counterpart of ui_fonts[], loaded at the same sizes from a fixed-pitch
// font. Used for text where columns must line up (log view, device terminal).
extern ui_font_st ui_mono_fonts[UI_MAX_FONT_COUNT];



/// @brief: Glyph slots for the non-ASCII letters provided by the UI fonts.
///
/// The FT81X ROM fonts (and the simulator's FreeType tables) only cover the
/// ASCII range 0x20..0x7E. The Nordic letters needed by the Finnish/Swedish
/// translations are remapped into otherwise-unused low control-code slots, so
/// that every target's per-font glyph table stays 128 entries wide and the
/// signed-char width lookups keep working. Source strings stay UTF-8; the
/// conversion happens at draw time via uv_ui_str_to_glyphs().
#define UV_UI_GLYPH_a_UML		0x01	///< ä  U+00E4
#define UV_UI_GLYPH_o_UML		0x02	///< ö  U+00F6
#define UV_UI_GLYPH_a_RING		0x03	///< å  U+00E5
#define UV_UI_GLYPH_A_UML		0x04	///< Ä  U+00C4
#define UV_UI_GLYPH_O_UML		0x05	///< Ö  U+00D6
#define UV_UI_GLYPH_A_RING		0x06	///< Å  U+00C5


/// @brief: Decodes one UTF-8 codepoint from *str_ptr and advances *str_ptr
/// past the consumed byte(s). Malformed/truncated sequences consume one byte.
uint32_t uv_ui_utf8_next(const char **str_ptr);

/// @brief: Maps a Unicode codepoint to a 0..127 font glyph slot. ASCII passes
/// through unchanged.
///
/// @param nordic_glyphs: when true the target font carries the Nordic letters in
/// the UV_UI_GLYPH_* slots, so ä ö å Ä Ö Å map there. When false (a plain ROM
/// font that lacks those glyphs) they fall back to the closest base ASCII letter
/// (a o a A O A) so the text stays legible instead of showing blanks.
/// Returns '?' for other codepoints that have no glyph.
uint8_t uv_ui_codepoint_glyph(uint32_t codepoint, bool nordic_glyphs);

/// @brief: Converts a UTF-8 string into single-byte font glyph slots written to
/// *dst* (at most *dst_len* bytes including the null terminator). '\n'/'\r'/'\0'
/// pass through so existing line-splitting keeps working. *nordic_glyphs* is
/// forwarded to uv_ui_codepoint_glyph(). Returns the number of glyph bytes
/// written (excluding the terminator).
uint16_t uv_ui_str_to_glyphs(const char *src, char *dst, uint16_t dst_len,
		bool nordic_glyphs);



typedef enum {
	UI_VALIGN_TOP = 0,
	UI_VALIGN_CENTER = 0x400
} ui_valign_e;
#define UI_VALIGN_MASK 		0x400



typedef enum {
	UI_HALIGN_LEFT = 0,
	UI_HALIGN_CENTER = 0x200,
	UI_HALIGN_RIGHT = 0x800
} ui_halign_e;
#define UI_HALIGN_MASK 		(0x200 | 0x800)



typedef enum {
	UI_ALIGN_LEFT_TOP = UI_HALIGN_LEFT | UI_VALIGN_TOP,
	UI_ALIGN_LEFT_CENTER = UI_HALIGN_LEFT | UI_VALIGN_CENTER,
	UI_ALIGN_RIGHT_TOP = UI_HALIGN_RIGHT | UI_VALIGN_TOP,
	UI_ALIGN_RIGHT_CENTER = UI_HALIGN_RIGHT | UI_VALIGN_CENTER,
	UI_ALIGN_CENTER = UI_HALIGN_CENTER | UI_VALIGN_CENTER,
	UI_ALIGN_CENTER_TOP = UI_HALIGN_CENTER | UI_VALIGN_TOP
} ui_align_e;



typedef enum {
	COLOR_MODE_RGB = 0,
	COLOR_MODE_GRAYSCALE
} ui_color_modes_e;



/// @brief: Width of the LCD in pixels
#define LCD_W_PX		(CONFIG_FT81X_HSIZE)



/// @brief: Height of the LCD in pixels
#define LCD_H_PX		(CONFIG_FT81X_VSIZE)



#define LCD_WPPT(w_ppt) ((int32_t) LCD_W_PX * (w_ppt) / 1000)
#define LCD_HPPT(h_ppt)	((int32_t) LCD_H_PX * (h_ppt) / 1000)



/// @brief: Color typedef
typedef uint32_t color_t;
typedef struct __attribute__((packed)) {
	union {
		struct {
			uint8_t b;
			uint8_t g;
			uint8_t r;
			uint8_t a;
		};
		color_t color;
	};
} color_st;



/// @brief: Conerts *color_t* type to *color_st* struture. Also applies
/// the grayscale and other global modification sin uv_ui_common.
color_st uv_uic(color_t c);


// Macro which should be used when colors are assigned. This is to keep
// UI libraries compatible with different color spaces than ARGB8888.
// Give the color as C(0xAARRGGBB)
#define C(x)		(x)



/// @brief: Returns a color which is brightened by removing *value* amount of 8-bit color
/// from all R, G and B color channels
color_t uv_uic_brighten(color_t c, int8_t value);



/// @brief: Returns a color by adding *value* amount of alpha to the given color *c*
color_t uv_uic_alpha(color_t c, int16_t value);



/// @brief: Converts *c* to grayscale and returns it
color_t uv_uic_grayscale(color_t c);



/// @brief: Returns a color which is linearily interpolated between colors ca and cb.
/// t = 0 returns ca, t = 1000 returns cb. No boundary checks are done in the calculations.
color_t uv_uic_lerpi(int32_t t, color_t ca, color_t cb);



/// @brief: Copies the alpha channel from *dest* color to *src* color
static inline void uv_uic_copy_alpha(color_t *dest, color_t *src) {
	((color_st*) dest)->a = ((color_st *)src)->a;
}



/// @brief: Struct for individual object's bounding box.
typedef struct {
	/// @brief: local left-most x coordinate relative to the parent
	int16_t x;
	/// @brief: Local top-most y-coordinate relative to the parent
	int16_t y;
	union {
		/// @brief: Width, growing to right
		int16_t width;
		int16_t w;
	};
	union {
		/// @brief: Height, growing to bottom
		int16_t height;
		int16_t h;
	};
} uv_bounding_box_st;
typedef uv_bounding_box_st uv_bb_st;



static inline bool uv_bb_is_null(uv_bounding_box_st *bb) {
	return bb->x == 0 &&
			bb->y == 0 &&
			bb->width == 0 &&
			bb->height == 0;
}



/// @brief: Initializes the UI LCD driver module
///
/// @return: True if touchscreen calibration was requested,
/// otherwise false.
bool uv_ui_init(void);



/// @brief: Destroys the GUI
void uv_ui_destroy(void);



/// @brief: Swaps the display list buffers and makes all latest UI modifications visible
/// on the LCD display.
void uv_ui_dlswap(void);



/// @brief: Sets the backlight brightness
///
/// @param percent: The percen tof the backlight. 0 = minimum, 100 = maximum
void uv_ui_set_backlight(uint8_t percent);



/// brief: Returns the current backlight brightness
uint8_t uv_ui_get_backlight(void);



/// @brief: Clears the whole screen to color **c**
void uv_ui_clear(color_t c);



/// @brief: Returns true if the low level UI requests for the GUI display to be refreshed.
/// This can happen for example if the window was resized
bool uv_ui_get_refresh_request(void);



#if !CONFIG_W25Q128
/// @brief: Declaration of unused types for external memories that are not used
typedef void uv_w25q128_st;
#endif
/// @brief: Loads and decompresses a jpg image to the media RAM of FT81x from external memory module.
/// The destination address is managed by an internal bump allocator. Use uv_uimedia_free to
/// release the bitmap and compact the remaining allocations.
///
/// @return: The number of bytes that the image took from the memory. Since
/// the image is decompressed, the returned value is larger than the downloaded value.
/// In case of error, 0 is returned.
///
/// @note: Supported images which can be downloaded are baseline jpgs and 8-bit depth pngs with alpha channel.
/// To export usable images out from GIMP, disable all checkboxes in the export-dialog for the specific
/// file format. Baseline JPGs can be exported by unchecking the "Progressive" checkbox.
/// Gimp exports PNGs in PNG32-mode, which has to be converted to PNG8 with RGBA4444 color format.
/// The best tool for this is *pngquant*, which is used like this:
/// ´´´´pngquant 256 -f -o output.png input.png´´´´
/// Where 256 is the number of colors used. It can be smaller to reduce the file size, but it should be
/// in power of 2, i.e. 256, 128, 64 or 32. As only 8 bit depth pngs are supported, 16, 8, 4 or 2 should
/// not be used.
/// After these steps, the media should be loaded to the mcu with:
/// ´´´´uvcan --nodeid 0xD --loadmedia path/to/image.png´´´´
///
/// @note: Currently known bugs:
/// * FT81X cannot parse small Paletted PNG files (so called PNG-8 files).
/// The file size for successful parsing is somewhere 373 and 155 bytes. To be sure, dont parse
/// Paletted PNG files which are smaller than 373 bytes.
/// * Inkscape and Gimp seem to have problems exporting PNG's the way that FT81x can read them
/// if there isn't any semitransparent pixels in the image. This is because FT81X supports
/// png's only with alpha channel. To fix this, add some transparency into the image
///
/// @param exmem: The external non-volatile memory module to be used for data download
/// @param filename: The filename of the image. The file should be found from *exmem*.
uint32_t uv_uimedia_newbitmapexmem(uv_uimedia_st *bitmap,
		uv_w25q128_st *exmem, const char *filename);

#if CONFIG_TARGET_LINUX || CONFIG_TARGET_WIN
/// @brief: Host-only variant of uv_uimedia_newbitmapexmem that decodes a PNG
/// image straight from a memory buffer (e.g. one compiled into the binary)
/// instead of reading a file. *name* is a unique key used to cache the decoded
/// bitmap and to look it up again at draw time, mirroring the role the filename
/// plays in the file-based variant (so it must be non-empty).
uint32_t uv_uimedia_newbitmapexmem_mem(uv_uimedia_st *bitmap,
		const char *name, const uint8_t *data, uint32_t datalen);
#endif

/// @brief: Frees a bitmap previously allocated with uv_uimedia_newbitmapexmem.
/// On embedded targets, compacts remaining allocations in FT81X RAM and updates
/// all owner pointers. The bitmap struct is zeroed after freeing.
void uv_uimedia_free(uv_uimedia_st *bitmap);



/// @brief: Extended function to draw bitmaps
void uv_ui_draw_bitmap_ext(uv_uimedia_st *bitmap, int16_t x, int16_t y,
		int16_t w, int16_t h, uint32_t wrap, color_t c);



/// @brief: Draws the bitmap in (*x*, *y*) location (left-top corner)
/// stored in memory at address *addr*
///
/// @param align: Specifies which part of the image is located on (*x*, *y*) coordinates
/// @param c: Blend color. If the bitmap should be drawn withouth any blend color, give C(0xFFFFFFFF)
static inline void uv_ui_draw_bitmap(uv_uimedia_st *bitmap, int16_t x, int16_t y) {
	uv_ui_draw_bitmap_ext(bitmap, x, y, bitmap->width, bitmap->height, 0, C(0xFFFFFFFF));
}



/// @brief: Draws a filled circle to the screen
///
/// @param x: The X coordinate of the point's center
/// @param y: The Y coordinate of the point's center
/// @param color: The color of the point
/// @param diameter: The point diameter in pixels
void uv_ui_draw_point(int16_t x, int16_t y, color_t color, uint16_t diameter);



/// @brief: Helper function for drawing shadow points
void uv_ui_draw_shadowpoint(int16_t x, int16_t y,
		color_t color, color_t highlight_c, color_t shadow_c, uint16_t diameter);



/// @brief: Draws a filled rounded rectangle on the screen
///
/// @param x: The X coordinate of the upper left corner
/// @param y: The Y coordinate of the upper left corner
/// @param wdith: Width of the rectangle in pixels
/// @param height: Height of the rectangle in pixels
/// @param radius: The rounding radius in the corners
/// @param color: The fill color
void uv_ui_draw_rrect(const int16_t x, const int16_t y,
		const uint16_t width, const uint16_t height,
		const uint16_t radius, const color_t color);



/// @brief: helper function to draw a shadowed rounded rectangle
void uv_ui_draw_shadowrrect(const int16_t x, const int16_t y,
		const uint16_t width, const uint16_t height,
		const uint16_t radius, const color_t color,
		const color_t highlight_c, const color_t shadow_c);



/// @brief: Draws a single line on the screen
void uv_ui_draw_line(const int16_t start_x, const int16_t start_y,
		const int16_t end_x, const int16_t end_y,
		const uint16_t width, const color_t color);



typedef struct {
	int16_t x;
	int16_t y;
} uv_ui_linestrip_point_st;



typedef enum {
	UI_STRIP_TYPE_LINE = 0,
	UI_STRIP_TYPE_RIGHT,
	UI_STRIP_TYPE_LEFT,
	UI_STRIP_TYPE_ABOVE,
	UI_STRIP_TYPE_BELOW
} uv_ui_strip_type_e;



/// @brief: draws a line strip on the screen
///
/// @param points: Buffer of the point coordinates
/// @param type: The type of the strip. Refer to FT81X manual for different types.
void uv_ui_draw_linestrip(const uv_ui_linestrip_point_st *points,
		const uint16_t point_count, const uint16_t line_width, const color_t color,
		const uv_ui_strip_type_e type);



/// @brief: Draws a filled polygon defined by *points*. The polygon should be
/// convex. The points are given in order around the perimeter; the shape is
/// implicitly closed (last point connects back to the first).
///
/// @param points: Buffer of the perimeter point coordinates
/// @param point_count: Number of points (>= 3)
/// @param color: The fill color
void uv_ui_draw_polygon(const uv_ui_linestrip_point_st *points,
		const uint16_t point_count, const color_t color);



/// @brief: Structure for the touchscreen transform matrix
typedef struct {
	uint32_t mat[6];
} ui_transfmat_st;



/// @brief: Trigger the touch screen calibration sequence
///
/// @param transform_matrix: If given, function will write the transform matrix information
/// to the address pointed by this parameter. Note that 6 words (6*4 bytes) should be
/// reserved for the transform matrix.
void uv_ui_touchscreen_calibrate(ui_transfmat_st *transform_matrix);



/// @brief: Sets the transform matrix data. This should be called by the user application
/// if such transform matrix data already exists in the non-volatile memory
void uv_ui_touchscreen_set_transform_matrix(ui_transfmat_st *transform_matrix);



/// @brief: Gets the touch from the FT81X touchpanel
///
/// @return: True if the screen is touched, false if it is not touched
///
/// @param x: Pointer to where the x px coordinate will be written (or NULL)
/// @param y: Pointer to where the y px coordinate will be written (or NULL)
bool uv_ui_get_touch(int16_t *x, int16_t *y);


/// @brief: Returns and clears the mouse-wheel movement accumulated since the
/// previous call, in wheel notches (positive = scrolled up / away from the user,
/// negative = down). Implemented on the host (Linux/Windows) UI backends; returns
/// 0 on targets without a mouse wheel.
int16_t uv_ui_get_scroll(void);



/// @brief: Returns the key pressed. If no keys were pressed,
/// returns '\0'. This is implemented only on targets with a physical keyboard.
char uv_ui_get_key_press(void);


/// @brief: Key code the backends report for a paste request (ctrl+V). ASCII SYN,
/// which is what ctrl+V has always meant, so it cannot collide with a typed
/// character or with the other keys the backends report.
#define UI_KEY_PASTE		0x16

/// @brief: Copy (ctrl+C) and cut (ctrl+X) requests, the ASCII ETX and CAN these
/// have always meant.
#define UI_KEY_COPY			0x03
#define UI_KEY_CUT			0x18

/// @brief: Caret movement keys, reported by the backends as control codes so
/// they travel through the same queue as ordinary characters without colliding
/// with any of them.
/// @brief: Shift+Tab, which walks the focus the other way.
#define UI_KEY_BACKTAB		0x0f

#define UI_KEY_LEFT			0x11
#define UI_KEY_RIGHT		0x12
#define UI_KEY_HOME			0x01
#define UI_KEY_END			0x05


/// @brief: Returns the system clipboard's text, or "" when it holds none or the
/// backend cannot reach it. The returned string is owned by the backend and is
/// only valid until the next call.
const char *uv_ui_get_clipboard(void);

/// @brief: Puts *text* on the system clipboard. Does nothing when the backend
/// cannot reach it.
void uv_ui_set_clipboard(const char *text);


/// @brief: Returns the next key press without consuming it, or '\0' when the
/// queue is empty. Lets the display claim the keys it owns (Tab moves the
/// focus) while leaving everything else for the focused object.
char uv_ui_peek_key_press(void);


#if CONFIG_TARGET_WEB
/// @brief: Tells the browser backend where a text field is in the frame being
/// drawn, in display pixels. A touch on one brings up the phone's on-screen
/// keyboard, which a canvas cannot otherwise do. Called by the text fields as
/// they draw.
void uv_ui_web_text_field(int16_t x, int16_t y, int16_t width, int16_t height);
#endif


/// @brief: Sets the color mode for the ft81x. The mode affects  how different colors
/// are drawn on the screen.
void uv_ui_set_color_mode(ui_color_modes_e value);


ui_color_modes_e uv_ui_get_color_mode(void);



/// @brief: Sets the grayscale luminosity correction. value should be INT8_MIN + 1 ... INT8_MAX,
/// 0 is the default value. Can be used to finetune the grayscale color luminosity.
void uv_ui_set_grayscale_luminosity(int8_t value);



/// @brief: uses the FT81X co-processor to draw a text string to the display.
void uv_ui_draw_string(char *str, ui_font_st *font,
		int16_t x, int16_t y, ui_align_e align, color_t color);



/// @brief: Returns the font height in pixels
static inline uint8_t uv_ui_get_font_height(ui_font_st *font) {
	return font->char_height;
}



/// @brief: Returns the height of string. Takes account the font height and the line count
int16_t uv_ui_get_string_height(char *str, ui_font_st *font);



/// @brief: Returns the width of the string in pixels. Note that since characters are different
/// widths, the width of every character has to be read from the FT81X and this takes
/// relatively long time.
int16_t uv_ui_get_string_width(char *str, ui_font_st *font);


int16_t uv_str_get_line_count(const char *str);

/// @brief: Returns the next line or end of string
const char *uv_str_next_line(const char *str);


/// @brief: Sets the drawing mask which masks all drawing functions to the masked area
void uv_ui_set_mask(int16_t x, int16_t y, int16_t width, int16_t height);

/// @brief: OpenGL impelemtetaion of mask is commented since it takes long time to render the screen.
/// This forces the mask
#if CONFIG_TARGET_LINUX || CONFIG_TARGET_WIN
void uv_ui_force_mask(int16_t x, int16_t y, int16_t width, int16_t height);
#else
static inline void uv_ui_force_mask(int16_t x, int16_t y, int16_t width, int16_t height) {
	uv_ui_set_mask(x, y, width, height);
}
#endif



bool uv_ui_is_visible(const int16_t x, const int16_t y,
		const int16_t width, const int16_t height);




/// @brief: Shows the configuration window that is triggered on start up to
/// define all the configuration settings for the hardware, such as the CAN device and
/// non-volatile memory storage path.
///
/// @param style: The UI style to render the window with. Pass NULL to use the
/// backend's own built-in style.
// forward declaration: the full uv_uistyle_st lives in ui/uv_ui_styles.h, which
// includes this header, so it cannot be included back here
typedef struct uv_uistyle_st uv_uistyle_st;
void uv_ui_confwindow_exec(const uv_uistyle_st *style);



/// @brief: Backend implementations of the drawing / touch primitives.
///
/// The public uv_ui_* functions above are thin wrappers implemented in the
/// backend-neutral uv_ui_common.c: they call the matching *_impl (provided by
/// the active backend, uv_ft81x.c or uv_ui_opengl.c) and, when CONFIG_UI_REMOTE
/// is set, tee the call into the remote UI encoder. Backends define the *_impl
/// symbols; nothing else should call them directly except internal backend code
/// that must bypass the remote tee (e.g. the touchscreen calibration screen).
void uv_ui_dlswap_impl(void);
void uv_ui_clear_impl(color_t c);
void uv_ui_draw_bitmap_ext_impl(uv_uimedia_st *bitmap, int16_t x, int16_t y,
		int16_t w, int16_t h, uint32_t wrap, color_t c);
void uv_ui_draw_point_impl(int16_t x, int16_t y, color_t color, uint16_t diameter);
void uv_ui_draw_rrect_impl(const int16_t x, const int16_t y,
		const uint16_t width, const uint16_t height,
		const uint16_t radius, const color_t color);
void uv_ui_draw_line_impl(const int16_t start_x, const int16_t start_y,
		const int16_t end_x, const int16_t end_y,
		const uint16_t width, const color_t color);
void uv_ui_draw_linestrip_impl(const uv_ui_linestrip_point_st *points,
		const uint16_t point_count, const uint16_t line_width, const color_t color,
		const uv_ui_strip_type_e type);
void uv_ui_draw_polygon_impl(const uv_ui_linestrip_point_st *points,
		const uint16_t point_count, const color_t color);
void uv_ui_draw_string_impl(char *str, ui_font_st *font,
		int16_t x, int16_t y, ui_align_e align, color_t color);
void uv_ui_set_mask_impl(int16_t x, int16_t y, int16_t width, int16_t height);
bool uv_ui_get_touch_impl(int16_t *x, int16_t *y);


// The remote UI encoder uses the types declared above; include it here so the
// public wrappers in uv_ui_common.c can call the encode hooks.
#include "uv_ui_remote.h"


#endif

#endif /* UV_UI_COMMON_H_ */
