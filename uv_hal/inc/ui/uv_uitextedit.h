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


#ifndef UV_HAL_INC_UI_UV_UITEXTEDIT_H_
#define UV_HAL_INC_UI_UV_UITEXTEDIT_H_

#include "uv_utilities.h"
#include "uv_ui.h"


#if CONFIG_UI


/// @brief: Cursor blink half-period in milliseconds (host targets' in-place edit)
#define UITEXTEDIT_CURSOR_BLINK_MS	500


/// @brief: Bitmask flags controlling textedit behavior.
typedef enum {
	UITEXTEDIT_FLAG_NONE	= 0,
	/// @brief: Rejects newline characters so the buffer never contains '\n'.
	UITEXTEDIT_FLAG_ONELINE	= (1u << 0),
	/// @brief: Command-line mode (host targets). The application gives the field
	/// the focus (uv_uitextedit_set_focused): while focused it captures every key
	/// press and shows a steady (non-blinking) cursor, Enter raises
	/// uv_uitextedit_submitted() WITHOUT dropping focus, and clicks elsewhere
	/// never blur it. With CONFIG_UI_ENABLEFOCUS Tab and clicks move the focus to
	/// and from it as for any other object. Used for persistent command lines (e.g. a
	/// terminal or a log console). On MCU targets this has no effect — the field
	/// keeps using the on-screen keyboard as usual.
	UITEXTEDIT_FLAG_CMDLINE	= (1u << 1),
	/// @brief: Password mode: the field's content is drawn masked (each character
	/// shown as '*') instead of in the clear. The buffer still holds the real text
	/// (uv_uitextedit_get_text() returns it) - only the on-screen rendering and the
	/// cursor position are masked.
	UITEXTEDIT_FLAG_PASSWORD = (1u << 2)
} uv_uitextedit_flags_e;


/// @brief: Editable text field. Behaves like uidigitedit but for strings:
/// on MCU targets a click opens the on-screen keyboard, on TARGET_LINUX and TARGET_WIN
/// a click activates an in-place cursor and characters are read from the
/// host keyboard. Edit is committed by Enter or by clicking outside the field.
typedef struct {
	EXTENDS(uv_uilabel_st);

	/// @brief: Caller-owned text buffer. The widget reads/writes it directly.
	char *buffer;
	/// @brief: Size of *buffer* in bytes, including the null terminator.
	uint16_t buf_len;
	/// @brief: Optional title text drawn below the field, and also used as
	/// the on-screen keyboard popup title on MCU targets. NULL = no title.
	char *title;
	color_t bg_color;
	bool changed;
	const uv_uistyle_st *style;
	/// @brief: Bitmask of UITEXTEDIT_FLAG_*.
	uv_uitextedit_flags_e flags;
#if CONFIG_TARGET_LINUX || CONFIG_TARGET_WIN
	bool editing;
	/// @brief: Caret position as an index into the buffer, i.e. how many
	/// characters sit before it. Typing, pasting and deleting all happen here
	/// rather than at the end of the text.
	uint16_t cursor;
	bool was_touched;
	uint16_t blink_ms;
	/// @brief: Set for one step cycle when Enter is pressed in command-line mode
	/// (UITEXTEDIT_FLAG_CMDLINE). See uv_uitextedit_submitted().
	bool submitted;
#endif
} uv_uitextedit_st;


#undef this
#define this ((uv_uitextedit_st*)me)


/// @brief: Initializes the textedit. *buffer* must remain valid for the
/// lifetime of the widget. If *buffer* does not yet contain a null-terminated
/// string, it is initialized to a zero-length string.
/// *flags* is a bitmask of UITEXTEDIT_FLAG_*; pass UITEXTEDIT_FLAG_NONE for defaults.
void uv_uitextedit_init(void *me, char *buffer, uint16_t buf_len,
		uv_uitextedit_flags_e flags, const uv_uistyle_st *style);


/// @brief: Replaces the current text with *text*. Truncates to buf_len-1.
/// Does not set the *changed* flag (programmatic update, not a user edit).
void uv_uitextedit_set_text(void *me, const char *text);


static inline const char *uv_uitextedit_get_text(void *me) {
	return this->buffer;
}


/// @brief: Returns true for one step cycle after the user committed an edit
/// (Enter pressed, on-screen keyboard accepted, or focus lost on host targets).
static inline bool uv_uitextedit_value_changed(void *me) {
	return this->changed;
}


/// @brief: Command-line mode only: sets whether this field currently owns the
/// keyboard. While focused it captures key presses and draws its cursor; while
/// not, it is inert and leaves the keys for whichever field is focused (only ever
/// one at a time). No-op on MCU targets.
///
/// With CONFIG_UI_ENABLEFOCUS this is the focus of the display, taken from the
/// object which had it. The field has to be added to its window before. Call it
/// when the field should become active, not every cycle: that would take the
/// focus back from what the user moved it to.
void uv_uitextedit_set_focused(void *me, bool focused);


/// @brief: Command-line mode only: returns true for the single cycle in which the
/// user pressed Enter (focus is kept). The typed line is still in the buffer;
/// read uv_uitextedit_get_text() then uv_uitextedit_set_text(me, "") to clear.
static inline bool uv_uitextedit_submitted(void *me) {
#if CONFIG_TARGET_LINUX || CONFIG_TARGET_WIN
	return this->submitted;
#else
	(void) me;
	return false;
#endif
}


/// @brief: Sets the horizontal alignment of the field's text (e.g. ALIGN_CENTER,
/// the default, or ALIGN_CENTER_LEFT). Reuses the inherited label alignment.
static inline void uv_uitextedit_set_align(void *me, alignment_e align) {
	((uv_uilabel_st *) me)->align = align;
	uv_ui_refresh(me);
}


/// @brief: Sets the title text drawn below the field, also used as
/// the on-screen keyboard popup title on MCU targets.
static inline void uv_uitextedit_set_title(void *me, char *value) {
	this->title = value;
}

static inline char *uv_uitextedit_get_title(void *me) {
	return this->title;
}


static inline void uv_uitextedit_set_bg_color(void *me, color_t c) {
	this->bg_color = c;
}


static inline void uv_uitextedit_set_text_color(void *me, color_t c) {
	uv_uilabel_set_color(me, c);
}


static inline void uv_uitextedit_set_font(void *me, uv_font_st *font) {
	uv_uilabel_set_font(me, font);
}

static inline uv_font_st *uv_uitextedit_get_font(void *me) {
	return uv_uilabel_get_font(me);
}


void uv_uitextedit_draw(void *me, const uv_bounding_box_st *pbb);


#undef this

#endif

#endif /* UV_HAL_INC_UI_UV_UITEXTEDIT_H_ */
