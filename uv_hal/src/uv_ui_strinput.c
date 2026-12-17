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

#include "uv_ui_strinput.h"
#include <string.h>
#include "uv_ui_common.h"
#include "uv_rtos.h"

#if CONFIG_UI


typedef struct {
	// NULL when nobody is asking for text
	char *buffer;
	uint16_t buf_len;
	uint8_t events;
} strinput_st;

static strinput_st strinput = {};
#define this (&strinput)


void uv_ui_strinput_begin(char *buffer, uint16_t buf_len) {
	taskENTER_CRITICAL();
	this->buffer = buffer;
	this->buf_len = buf_len;
	this->events = UV_UI_STRINPUT_EVENT_NONE;
	taskEXIT_CRITICAL();
}


void uv_ui_strinput_end(void) {
	taskENTER_CRITICAL();
	this->buffer = NULL;
	this->events = UV_UI_STRINPUT_EVENT_NONE;
	taskEXIT_CRITICAL();
}


bool uv_ui_strinput_is_active(void) {
	return (this->buffer != NULL);
}


uint8_t uv_ui_strinput_get_events(void) {
	taskENTER_CRITICAL();
	uint8_t ret = this->events;
	// enter stays, so that nothing is added to a text that was accepted
	this->events &= (uint8_t) ~UV_UI_STRINPUT_EVENT_CHANGED;
	taskEXIT_CRITICAL();
	return ret;
}


bool uv_ui_strinput_is_valid(uint32_t codepoint) {
	bool ret;
	if (codepoint < 0x80u) {
		ret = (codepoint >= 0x20u) && (codepoint != 0x7Fu);
	}
	else {
		ret = (uv_ui_codepoint_glyph(codepoint, true) != (uint8_t) '?');
	}
	return ret;
}


/// @brief: Removes the last character of *str*
static void erase_last(char *str) {
	size_t len = strlen(str);
	if (len > 0) {
		// a character can be several bytes of UTF-8 (ä, ö), and
		// leaving half of a sequence behind would render as garbage
		len--;
		while ((len > 0) &&
				(((uint8_t) str[len] & 0xC0u) == 0x80u)) {
			len--;
		}
		str[len] = '\0';
	}
	else {

	}
}


/// @brief: Handles a single character, which is *len* bytes at *str*. Returns
/// false if it couldn't be added.
static bool put_char(uint32_t codepoint, const char *str, size_t len) {
	bool ret = true;
	// The receiver can end between any two characters, and an other source
	// can be giving text at the same time
	taskENTER_CRITICAL();
	if ((this->buffer == NULL) ||
			((this->events & UV_UI_STRINPUT_EVENT_ENTER) != 0)) {
		ret = false;
	}
	else if (codepoint == (uint32_t) UV_UI_STRINPUT_BACKSPACE[0]) {
		erase_last(this->buffer);
		this->events |= UV_UI_STRINPUT_EVENT_CHANGED;
	}
	else if (codepoint == (uint32_t) UV_UI_STRINPUT_ENTER[0]) {
		this->events |= UV_UI_STRINPUT_EVENT_ENTER;
	}
	// a lone byte over the ASCII range is not valid UTF-8
	else if (uv_ui_strinput_is_valid(codepoint) &&
			((codepoint < 0x80u) || (len > 1))) {
		size_t text_len = strlen(this->buffer);
		if ((text_len + len) < this->buf_len) {
			memcpy(&this->buffer[text_len], str, len);
			this->buffer[text_len + len] = '\0';
			this->events |= UV_UI_STRINPUT_EVENT_CHANGED;
		}
		else {
			ret = false;
		}
	}
	else {
		// skip the characters that are not valid
	}
	taskEXIT_CRITICAL();
	return ret;
}


bool uv_ui_strinput_put(const char *str) {
	bool ret = uv_ui_strinput_is_active();
	bool enter = false;
	while (ret && !enter && (*str != '\0')) {
		const char *c = str;
		uint32_t codepoint = uv_ui_utf8_next(&str);
		ret = put_char(codepoint, c, (size_t) (str - c));
		enter = (codepoint == (uint32_t) UV_UI_STRINPUT_ENTER[0]);
	}
	return ret;
}


#undef this


void uv_ui_strline_clear(uv_ui_strline_st *this) {
	this->str[0] = '\0';
	this->out[0] = '\0';
}


const char *uv_ui_strline_take(uv_ui_strline_st *this) {
	const char *ret = NULL;
	if (this->str[0] != '\0') {
		strcpy(this->out, this->str);
		this->str[0] = '\0';
		ret = this->out;
	}
	else {

	}
	return ret;
}


const char *uv_ui_strline_key(uv_ui_strline_st *this, const char *key,
		uint16_t max_len) {
	const char *ret = NULL;
	if (strcmp(key, UV_UI_STRINPUT_ENTER) == 0) {
		ret = uv_ui_strline_take(this);
		if (ret == NULL) {
			ret = UV_UI_STRINPUT_ENTER;
		}
		else {

		}
	}
	else if (strcmp(key, UV_UI_STRINPUT_BACKSPACE) == 0) {
		if (this->str[0] != '\0') {
			erase_last(this->str);
		}
		else {
			ret = UV_UI_STRINPUT_BACKSPACE;
		}
	}
	else {
		const char *next = key;
		uint32_t codepoint = uv_ui_utf8_next(&next);
		size_t key_len = (size_t) (next - key);
		size_t len = strlen(this->str) + key_len;
		if (uv_ui_strinput_is_valid(codepoint) &&
				((codepoint < 0x80u) || (key_len > 1)) &&
				(len <= max_len) &&
				(len < sizeof(this->str))) {
			strncat(this->str, key, key_len);
		}
		else {

		}
	}
	return ret;
}


#endif
