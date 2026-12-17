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

#ifndef UV_HAL_INC_UV_UI_STRINPUT_H_
#define UV_HAL_INC_UV_UI_STRINPUT_H_

#include <uv_hal_config.h>
#include <stdint.h>
#include <stdbool.h>

/// @file: String input interface of the UI library.
///
/// Connects whoever asks the user for a text (uv_uikeyboard) to whoever has it.
/// The text can be given a whole string at a time, so a source that has a real
/// keyboard doesn't have to press the on-screen keys one by one. The simulator
/// gives the lines typed with the PC's keyboard through this, and the remote UI
/// can do the same.
///
/// The receiver calls uv_ui_strinput_begin() when it starts asking, polls
/// uv_ui_strinput_get_events() and calls uv_ui_strinput_end() when done.
/// The sources call uv_ui_strinput_put(), from any task.
///
/// The strings are edited straight into the receiver's buffer, this module
/// doesn't store them.

#if CONFIG_UI

/// @brief: Removes the last character of the text
#define UV_UI_STRINPUT_BACKSPACE		"\b"
/// @brief: Accepts the text, i.e. the user is done with it
#define UV_UI_STRINPUT_ENTER			"\n"

typedef enum {
	UV_UI_STRINPUT_EVENT_NONE = 0,
	/// @brief: The text was edited
	UV_UI_STRINPUT_EVENT_CHANGED = (1 << 0),
	/// @brief: The text was accepted. It doesn't change after this.
	UV_UI_STRINPUT_EVENT_ENTER = (1 << 1)
} uv_ui_strinput_events_e;


/// @brief: Starts receiving text to *buffer*. Only one receiver can be active
/// at a time.
///
/// @param buffer: Null-terminated string. The input is added to the end of it.
/// Has to stay valid until uv_ui_strinput_end() is called.
/// @param buf_len: Size of *buffer* in bytes, including the null-termination
void uv_ui_strinput_begin(char *buffer, uint16_t buf_len);

/// @brief: Stops receiving text. The buffer is not touched after this.
void uv_ui_strinput_end(void);

/// @brief: Returns true when somebody is asking for text
bool uv_ui_strinput_is_active(void);

/// @brief: Returns and clears what has happened since the last call, as an OR'red
/// mask of uv_ui_strinput_events_e
uint8_t uv_ui_strinput_get_events(void);

/// @brief: Returns true if *codepoint* can be a part of the text. These are the
/// printable ASCII characters and the Nordic letters, which the fonts have.
bool uv_ui_strinput_is_valid(uint32_t codepoint);

/// @brief: Adds *str* to the end of the text. Can be called from any task, but
/// not from an interrupt.
///
/// @param str: UTF-8 string of any length. It can also contain
/// UV_UI_STRINPUT_BACKSPACE and UV_UI_STRINPUT_ENTER. Anything after an enter is
/// ignored. Characters that are not valid are skipped.
///
/// @return: False if nobody is asking for text or if all of it didn't fit, in
/// which case the beginning that did fit was added.
bool uv_ui_strinput_put(const char *str);


// --- typing a line -----------------------------------------------------------

/// @brief: Room for a typed line, null-termination included
#define UV_UI_STRLINE_LEN				128

/// @brief: Turns the keys of a real keyboard to strings for uv_ui_strinput_put().
///
/// The characters are collected to a line, which is given out on enter. Enter on
/// an empty line is the enter of the text itself. Backspace edits the line, and
/// when that is empty, it's given out right away to edit the text.
///
/// The line doesn't have to be typed on the device that asks for the text: the
/// remote UI's other end uses this and sends what comes out over the link.
typedef struct {
	/// @brief: The line so far, to be shown to the user
	char str[UV_UI_STRLINE_LEN];
	// the last string given out
	char out[UV_UI_STRLINE_LEN];
} uv_ui_strline_st;

/// @brief: Empties the line
void uv_ui_strline_clear(uv_ui_strline_st *this);

/// @brief: Handles one key
///
/// @param key: One UTF-8 character, UV_UI_STRINPUT_BACKSPACE or
/// UV_UI_STRINPUT_ENTER. Anything else is ignored.
/// @param max_len: The most bytes the line can have, null-termination excluded
///
/// @return: String to be given to uv_ui_strinput_put(), or NULL if there is
/// nothing to give yet. Valid until the next call.
const char *uv_ui_strline_key(uv_ui_strline_st *this, const char *key,
		uint16_t max_len);

/// @brief: Gives out the line without enter. Returns NULL if it's empty.
const char *uv_ui_strline_take(uv_ui_strline_st *this);


#endif

#endif /* UV_HAL_INC_UV_UI_STRINPUT_H_ */
