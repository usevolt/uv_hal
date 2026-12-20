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


#include <ui/uv_uiwindow.h>
#include "ui/uv_uilabel.h"


#if CONFIG_UI

#define this	((uv_uiwindow_st*) me)

#define SCROLLBAR_PADDING		2

static void draw_scrollbar(void *me, bool horizontal, const uv_bounding_box_st *pbb);

static void draw_scrollbar(void *me, bool horizontal, const uv_bounding_box_st *pbb) {
	int16_t x = uv_ui_get_xglobal(this);
	int16_t y = uv_ui_get_yglobal(this);
	int16_t w = uv_uibb(this)->width;
	int16_t h = uv_uibb(this)->height;
	int16_t bar_x = (horizontal) ? (x + SCROLLBAR_PADDING) :
			(x + w - CONFIG_UI_WINDOW_SCROLLBAR_WIDTH);
	int16_t bar_y = (horizontal) ? (y + h - CONFIG_UI_WINDOW_SCROLLBAR_WIDTH - SCROLLBAR_PADDING) :
			(y + SCROLLBAR_PADDING);
	int16_t bar_w = (horizontal) ? (w - SCROLLBAR_PADDING * 2) : CONFIG_UI_WINDOW_SCROLLBAR_WIDTH;
	int16_t bar_h = (horizontal) ? CONFIG_UI_WINDOW_SCROLLBAR_WIDTH : (h - SCROLLBAR_PADDING * 2);

	float scale;
	uint16_t handle_h;
	uint16_t handle_w;
	float pos_scale;
	int16_t handle_y;
	int16_t handle_x;
	if (horizontal) {
		scale = (this->content_bb.width == 0) ? 1.0f : ((float) w / this->content_bb.width);
		handle_w = bar_w * scale;
		handle_h = CONFIG_UI_WINDOW_SCROLLBAR_WIDTH;
		pos_scale = - (float) this->content_bb.x /
				(this->content_bb.width - uv_uibb(this)->width);
		handle_x = bar_x + ((bar_w - handle_w) * pos_scale);
		handle_y = bar_y;
	}
	else {
		scale = (this->content_bb.height == 0) ? 1.0f : ((float) h / this->content_bb.height);
		handle_w = CONFIG_UI_WINDOW_SCROLLBAR_WIDTH;
		handle_h = bar_h * scale;
		pos_scale = - (float) this->content_bb.y /
				(this->content_bb.height - uv_uibb(this)->height);
		handle_x = bar_x;
		handle_y = bar_y + ((bar_h - handle_h) * pos_scale);
	}

	// draw background
	uv_ui_draw_rrect(bar_x, bar_y, bar_w, bar_h,
			CONFIG_UI_WINDOW_SCROLLBAR_WIDTH / 2, this->bg_c);

	// draw handle
	uv_ui_draw_rrect(handle_x, handle_y, handle_w, handle_h,
			CONFIG_UI_WINDOW_SCROLLBAR_WIDTH / 2, this->handle_c);
}


/// @brief: Redraws this window
void uv_uiwindow_draw(void *me, const uv_bounding_box_st *pbb) {
	uv_bounding_box_st bb = *uv_uibb(this);
	bb.x = uv_ui_get_xglobal(this);
	bb.y = uv_ui_get_yglobal(this);
	if (bb.x < pbb->x) {
		bb.width -= pbb->x - bb.x;
		bb.x = pbb->x;
	}
	if (bb.y < pbb->y) {
		bb.height -= pbb->y - bb.y;
		bb.y = pbb->y;
	}
	if ((bb.x + bb.width) > (pbb->x + pbb->width)) {
		bb.width -= (bb.x + bb.width) - (pbb->x + pbb->width);
	}
	if ((bb.y + bb.height) > (pbb->y + pbb->height)) {
		bb.height -= (bb.y + bb.height) - (pbb->y + pbb->height);
	}

	uv_ui_set_mask(bb.x, bb.y, bb.width, bb.height);
	if (!this->transparent) {
		uv_ui_draw_rrect(bb.x, bb.y, bb.width, bb.height, 0, this->bg_c);
	}
	// note: the scrollbars are drawn by uv_uiwindow_draw_scrollbars(), called
	// after the children so they are not painted over by an edge child
}


void uv_uiwindow_draw_scrollbars(void *me, const uv_bounding_box_st *pbb) {
	// restore the window's own scissor mask: a child may have left it narrowed
	uv_ui_set_mask(uv_ui_get_xglobal(this), uv_ui_get_yglobal(this),
			uv_uibb(this)->width, uv_uibb(this)->height);
	if (this->content_bb.height > uv_uibb(this)->height) {
		draw_scrollbar(this, false, pbb);
	}
	if (this->content_bb.width > uv_uibb(this)->width) {
		draw_scrollbar(this, true, pbb);
	}
}

/// @brief: The area the children of *me* may draw in, in global coordinates:
/// this window's own content area, clipped to what the parent allows.
///
/// The content area starts at the content box's default position, which is
/// where a window that reserves a strip of itself puts its children -- the tab
/// window's header, the frame window's border, the tree object's header row.
/// That strip belongs to the window itself and the children are laid out below
/// and to the right of it, so it is no part of what they may paint on: without
/// it a scrolled tree drew its rows straight over the tabs above it.
static uv_bounding_box_st children_bb(void *me, const uv_bounding_box_st *pbb) {
	uv_bounding_box_st bb;
	bb.x = uv_ui_get_xglobal(this) + this->content_bb_xdef;
	bb.y = uv_ui_get_yglobal(this) + this->content_bb_ydef;
	bb.width = uv_uibb(this)->width - this->content_bb_xdef;
	bb.height = uv_uibb(this)->height - this->content_bb_ydef;
	// clip to the parent's area. Moving an edge in has to take the same off the
	// width or height, or the far edge moves out by as much as the near one
	// moved in.
	if (bb.x < pbb->x) {
		bb.width -= pbb->x - bb.x;
		bb.x = pbb->x;
	}
	if (bb.y < pbb->y) {
		bb.height -= pbb->y - bb.y;
		bb.y = pbb->y;
	}
	if ((bb.x + bb.width) > (pbb->x + pbb->width)) {
		bb.width -= (bb.x + bb.width) - (pbb->x + pbb->width);
	}
	if ((bb.y + bb.height) > (pbb->y + pbb->height)) {
		bb.height -= (bb.y + bb.height) - (pbb->y + pbb->height);
	}
	if (bb.width < 0) {
		bb.width = 0;
	}
	if (bb.height < 0) {
		bb.height = 0;
	}
	return bb;
}


void _uv_uiwindow_draw_children(void *me, const uv_bounding_box_st *pbb) {

	// What the children are clipped to. Handed down as their parent bounding
	// box, so that a child window clips its own children against it in turn,
	// and restored as the scissor mask after any child that drew, because a
	// child is free to narrow the mask for itself and several of them do.
	//
	// This is the window's own content area and not the box it was given: a
	// child that overflows its window -- one scrolled halfway out of view, say
	// -- is cut at the window's edge instead of painting over whatever the
	// window happens to sit on.
	uv_bounding_box_st bb = children_bb(this, pbb);
	// before the first child as well: a leaf object draws under whatever mask it
	// is handed, and uv_uiwindow_draw() left one that still covers the strip the
	// content area excludes
	uv_ui_set_mask(bb.x, bb.y, bb.width, bb.height);

	for (int16_t i = 0; i < this->objects_count; i++) {
		((uv_uiobject_st*) this->objects[i])->refresh = true;
		bool ret = _uv_uiobject_draw(this->objects[i], &bb);

		// ensure that scissors mask is not changed by child object
		if (ret) {
			uv_ui_set_mask(bb.x, bb.y, bb.width, bb.height);
		}
	}
}


static void _uv_uiwindow_draw(void *me, const uv_bounding_box_st *pbb) {
	uv_uiwindow_draw(this, pbb);
	_uv_uiwindow_draw_children(this, pbb);
	uv_uiwindow_draw_scrollbars(this, pbb);
}


void uv_uiwindow_init(void *me, uv_uiobject_st **const object_array,
		uint16_t object_array_len, const uv_uistyle_st *style) {
	uv_uiobject_init((uv_uiobject_st*) this);
	uv_bounding_box_init(&this->content_bb, 0, 0, 0, 0);
	this->content_bb_xdef = 0;
	this->content_bb_ydef = 0;
	this->content_autogrow = false;
	this->objects = object_array;
	this->objects_count = 0;
	this->objects_max = object_array_len;
	this->bg_c = style->window_c;
	this->handle_c = style->bg_c;
	this->dragging = false;
	this->bar_dragging = false;
	this->transparent = true;
	this->app_step_callb = NULL;
	this->user_ptr = NULL;
	uv_uiobject_set_draw_callb(this, &_uv_uiwindow_draw);
	uv_uiobject_set_touch_callb(this, &_uv_uiwindow_touch);
	uv_uiobject_set_step_callb(this, &uv_uiwindow_step);
#if CONFIG_UI_ENABLEFOCUS
	// marks this as something the focus traversal may descend into
	((uv_uiobject_st*) this)->is_window = true;
	this->focus_scope = false;
#endif
}



void uv_uiwindow_add(void *me, void *object, uv_bounding_box_st *bb) {
	if (this->objects_count >= this->objects_max) {
		// the object array is full. Writing past it would corrupt whatever
		// follows the array in memory, thus the object is not added.
		printf("uiwindow: object buffer full (%u objects), object not added\n",
				(unsigned int) this->objects_max);
	}
	else {
		uv_bounding_box_init(&((uv_uiobject_st*) object)->bb, bb->x, bb->y, bb->width, bb->height);
		((uv_uiobject_st*) object)->parent = this;
#if CONFIG_UI_ENABLEFOCUS
		// the focus held before the object was taken off the display may have been
		// given to another one since
		((uv_uiobject_st*) object)->focused = false;
#endif
		uv_ui_refresh(object);
		this->objects[this->objects_count++] = object;
		// grow the content bounding box to encompass this child (measured from the
		// content origin), so a scroll bar appears and dragging scrolls when the
		// children overflow the window. This is opt-in (uv_uiwindow_set_content_autogrow):
		// most windows are fixed layouts that must never scroll even if a child sits
		// on - or a pixel past - an edge. Explicit uv_uiwindow_set_contentbb() still
		// enables scrolling regardless of this flag.
		if (this->content_autogrow) {
			int16_t child_right = bb->x + bb->width;
			int16_t child_bottom = bb->y + bb->height;
			if (this->content_bb.width < child_right) {
				this->content_bb.width = child_right;
			}
			if (this->content_bb.height < child_bottom) {
				this->content_bb.height = child_bottom;
			}
		}
		// the content box is never smaller than the window itself
		if (this->content_bb.width < uv_uibb(this)->width) {
			this->content_bb.width = uv_uibb(this)->width;
		}
		if (this->content_bb.height < uv_uibb(this)->height) {
			this->content_bb.height = uv_uibb(this)->height;
		}
	}
}


void uv_uiwindow_addxy(void *me, void *object,
		int16_t x, int16_t y, uint16_t width, uint16_t height) {
	uv_bounding_box_st bb;
	bb.x = x;
	bb.y = y;
	bb.width = width;
	bb.height = height;
	uv_uiwindow_add(me, object, &bb);
}



void uv_uiwindow_remove(void *me, void *object) {
	bool found = false;
	if (me) {
		for (uint16_t i = 0; i < this->objects_count; i++) {
			// move all objects after the found object one slot higher
			if (found) {
				this->objects[i - 1] = this->objects[i];
			}
			if (((void*) this->objects[i]) == object) {
				found = true;
			}
		}
		// lastly reduce object count by 1
		if (found) {
			this->objects_count--;
			uv_ui_refresh(this);
		}
	}
}


void uv_uiwindow_send_to_back(void *me, void *object) {
	for (uint16_t i = 0; i < this->objects_count; i++) {
		if (this->objects[i] == object) {
			memmove(&this->objects[1], this->objects, sizeof(this->objects[0]) * i);
			this->objects[0] = object;
			uv_ui_refresh(this);
			break;
		}
	}
}



uv_bounding_box_st uv_uiwindow_get_contentbb(const void *me) {
	// if bounding box dimensions are 0, it is not set
	// and it should be initializes with window dimensions
	if (this->content_bb.width == 0) {
		this->content_bb.width = uv_uibb(this)->width;
	}
	if (this->content_bb.height == 0) {
		this->content_bb.height = uv_uibb(this)->height;
	}

	uv_bounding_box_st bb = this->content_bb;
	if (this->content_bb.width > uv_uibb(this)->width) {
		bb.height -= CONFIG_UI_WINDOW_SCROLLBAR_WIDTH + SCROLLBAR_PADDING;
	}
	if (this->content_bb.height > uv_uibb(this)->height) {
		bb.width -= CONFIG_UI_WINDOW_SCROLLBAR_WIDTH + SCROLLBAR_PADDING;
	}

	return bb;
}

void uv_uiwindow_set_contentbb(void *me, const int16_t width_px, const int16_t height_px) {
	this->content_bb.width = width_px;
	this->content_bb.height = height_px;
	uv_uiwindow_content_move(this, 0, 0);
	uv_ui_refresh(this);
}

void uv_uiwindow_set_content_autogrow(void *me, bool value) {
	this->content_autogrow = value;
}

void uv_uiwindow_content_move(const void *me, const int16_t dx, const int16_t dy) {
	if ((this->content_bb.x + dx) > this->content_bb_xdef) {
		this->content_bb.x = this->content_bb_xdef;
	}
	else if ((this->content_bb.x + dx) < -(this->content_bb.width - uv_uibb(this)->width)) {
		this->content_bb.x = -this->content_bb.width + uv_uibb(this)->width;
	}
	else {
		this->content_bb.x += dx;
	}

	if ((this->content_bb.y + dy) > this->content_bb_ydef) {
		this->content_bb.y = this->content_bb_ydef;
	}
	else if ((this->content_bb.y + dy) < -(this->content_bb.height - uv_uibb(this)->height)) {
		if (this->content_bb.height > uv_uibb(this)->height) {
			this->content_bb.y = -this->content_bb.height + uv_uibb(this)->height;
		}
		else {
			this->content_bb.y = this->content_bb_ydef;
		}
	}
	else {
		this->content_bb.y += dy;
	}
	if (dx || dy) {
		uv_ui_refresh(this);
	}
}




uv_uiobject_ret_e uv_uiwindow_step(void *me, uint16_t step_ms) {
	uv_uiobject_ret_e ret = UIOBJECT_RETURN_ALIVE;

	// call application step callback if one is assigned
	if ((this->app_step_callb != NULL) &&
			(((uv_uiobject_st*) this)->enabled)) {
		ret |= this->app_step_callb(this->user_ptr, step_ms);
	}

	if (!(ret & UIOBJECT_RETURN_KILLED)) {
		// call step functions for all children which are visible
		for (int16_t i = 0; i < this->objects_count; i++) {
			// call child object's step function
			if (this->objects[i]->step_callb) {
				ret |= uv_uiobject_step(this->objects[i], step_ms);
			}
			if (ret & UIOBJECT_RETURN_KILLED) {
				break;
			}
		}
	}
	return ret;
}

void _uv_uiwindow_touch(void *me, uv_touch_st *touch) {
	// touch event is unique for each children object

	int16_t i;
	for (i = this->objects_count - 1; i >= 0; i--) {
		uv_touch_st t2 = *touch;

		if (this->objects[i]->visible &&
				this->objects[i]->enabled &&
				this->objects[i]->vrtl_touch) {
			if (t2.action != TOUCH_NONE) {
				if (t2.action != TOUCH_DRAG) {
					t2.x -= uv_uibb(this->objects[i])->x + this->content_bb.x;
					t2.y -= uv_uibb(this->objects[i])->y + this->content_bb.y;
					if (t2.x > uv_uibb(this->objects[i])->width ||
							t2.y > uv_uibb(this->objects[i])->height ||
							t2.x < 0 ||
							t2.y < 0) {
						t2.action = TOUCH_NONE;
					}
				}
			}
			uv_touch_action_e touch_propagate = t2.action;

			// call child's touch callback
			this->objects[i]->vrtl_touch(this->objects[i], &t2);

			// check if the object changed the touch event.
			// This means that the touch event is processed and it shouldn't
			// be propagating to other objects.
			if (t2.action != touch_propagate) {
				touch->action = TOUCH_NONE;
			}
		}
	}
	// lastly handle own touch events
	// if touch events were still pending, check if scroll bars have been clicked or dragged
	if ((this->content_bb.width > uv_uibb(this)->width) ||
			(this->content_bb.height > uv_uibb(this)->height)) {
		if (touch->action == TOUCH_PRESSED) {
			this->dragging = true;
#if CONFIG_TARGET_LINUX || CONFIG_TARGET_WIN
			this->bar_dragging =
					(this->content_bb.height > uv_uibb(this)->height) &&
					(touch->x >= (uv_uibb(this)->width -
							CONFIG_UI_WINDOW_SCROLLBAR_WIDTH - SCROLLBAR_PADDING));
#endif
			touch->action = TOUCH_NONE;
		}
		else if (touch->action == TOUCH_RELEASED) {
			this->dragging = false;
			touch->action = TOUCH_NONE;
		}
		else if (touch->action == TOUCH_DRAG) {
			if (this->dragging) {
				if (this->bar_dragging) {
					// the handle follows the pointer: the content moves the other
					// way, by as much more as it is longer than the window
					uv_uiwindow_content_move(this, 0, -((int32_t) touch->y *
							this->content_bb.height / uv_uibb(this)->height));
				}
				else {
					uv_uiwindow_content_move(this, touch->x, touch->y);
				}
				touch->action = TOUCH_NONE;
			}
		}
		else {

		}
	}
	// if window is not transparent, touches are always catched
	if (!this->transparent && (touch->action != TOUCH_DRAG)) {
		touch->action = TOUCH_NONE;
	}
}

void uv_uiwindow_set_stepcallback(void *me,
		uv_uiobject_ret_e (*step)(void *, const uint16_t),
		void *user_ptr) {
	this->app_step_callb = step;
	this->user_ptr = user_ptr;
}


void uv_uiwindow_set_content_bb_default_pos(void *me,
		const int16_t x, const int16_t y) {
	this->content_bb_xdef = x;
	this->content_bb_ydef = y;
	this->content_bb.x = x;
	this->content_bb.y = y;
}

void uv_uiwindow_clear(void *me) {
	if (this->objects_count) {
		uv_ui_refresh(me);
	}
	this->objects_count = 0;
	uv_uiwindow_set_stepcallback(me, NULL, NULL);
	uv_uiobject_set_draw_callb(me, &_uv_uiwindow_draw);
}

void uv_uiwindow_set_transparent(void *me, bool value) {
	if (this->transparent != value) {
		uv_ui_refresh(this);
	}
	this->transparent = value;
}


void uv_uiwindow_set_enabled(void *me, bool value) {
	for (uint16_t i = 0; i < this->objects_count; i++) {
		uv_uiobject_set_enabled(this->objects[i], value);
	}
	uv_uiobject_set_enabled(this, value);
}





#endif


#if CONFIG_UI_ENABLEFOCUS

/// @brief: State carried through the recursive walk that finds the object which
/// should take the focus next.
typedef struct {
	// first focusable object in tree order, used to wrap around and as the
	// answer when nothing was focused
	uv_uiobject_st *first;
	// last focusable object seen so far; once the walk ends it is the last one
	// in the tree, which is where a backwards move wraps to
	uv_uiobject_st *last;
	// the object holding the focus now, if any
	uv_uiobject_st *current;
	// the focusable objects on either side of *current* in tree order
	uv_uiobject_st *next;
	uv_uiobject_st *prev;
	// set once *current* has been passed, so the following one is taken
	bool passed_current;
} uiwindow_focus_st;


/// @brief: Walks *win* and its nested windows in the order the objects were
/// added, which is the order the user sees them in.
static void focus_walk(uv_uiwindow_st *win, uiwindow_focus_st *w) {
	for (int16_t i = 0; i < win->objects_count; i++) {
		uv_uiobject_st *obj = (uv_uiobject_st*) win->objects[i];
		if (obj == NULL) {
			continue;
		}

		// A hidden or disabled object cannot be typed into, so Tab skips it
		// rather than parking the keyboard somewhere the user cannot see.
		if (obj->enablefocus &&
				obj->visible &&
				obj->enabled) {
			if (w->first == NULL) {
				w->first = obj;
			}
			if (w->passed_current &&
					(w->next == NULL)) {
				w->next = obj;
			}
			if (obj->focused) {
				w->current = obj;
				// whatever was last seen is the one before it
				w->prev = w->last;
				w->passed_current = true;
			}
			w->last = obj;
		}

		// Recurse into child windows. Recognised by the flag uv_uiwindow_init
		// sets, not by the step callback: a tab window installs its own, and
		// every field on screen lives inside one.
		if (obj->visible &&
				obj->is_window) {
			focus_walk((uv_uiwindow_st*) obj, w);
		}
	}
}


/// @brief: Returns the top-most visible window of *win*'s tree which keeps the
/// focus inside it, or NULL when there is none.
static uv_uiwindow_st *focus_scope_find(uv_uiwindow_st *win) {
	uv_uiwindow_st *ret = NULL;
	// the last object is the top-most one
	for (int16_t i = win->objects_count - 1; (i >= 0) && (ret == NULL); i--) {
		uv_uiobject_st *obj = (uv_uiobject_st*) win->objects[i];
		if ((obj != NULL) && obj->visible && obj->is_window) {
			ret = focus_scope_find((uv_uiwindow_st*) obj);
			if ((ret == NULL) && ((uv_uiwindow_st*) obj)->focus_scope) {
				ret = (uv_uiwindow_st*) obj;
			}
			else {
			}
		}
		else {
		}
	}
	return ret;
}


/// @brief: Takes the focus from every object of *win*'s tree. The hidden ones are
/// included: one left focused would hold the focus beside another once shown.
static void focus_clear_all(uv_uiwindow_st *win) {
	for (int16_t i = 0; i < win->objects_count; i++) {
		uv_uiobject_st *obj = (uv_uiobject_st*) win->objects[i];
		if (obj != NULL) {
			uv_uiobject_set_focused(obj, false);
			if (obj->is_window) {
				focus_clear_all((uv_uiwindow_st*) obj);
			}
			else {
			}
		}
		else {
		}
	}
}


/// @brief: Shared by the two directions: hands the focus to *target*.
static bool focus_move(uv_uiobject_st *current, uv_uiobject_st *target) {
	bool ret = false;
	if ((target != NULL) &&
			(target != current)) {
		// not just from *current*: an object outside the focus scope may have it
		uv_uiwindow_set_focus(target);
		ret = true;
	}
	else {
		// nothing focusable on screen, or it is the only one and already has it
	}
	return ret;
}


bool uv_uiwindow_focus_next(void *me) {
	uiwindow_focus_st w = { 0 };
	uv_uiwindow_st *scope = focus_scope_find(me);
	focus_walk((scope != NULL) ? scope : me, &w);

	// after the last one, wrap around to the first
	uv_uiobject_st *target = (w.next != NULL) ? w.next : w.first;
	return focus_move(w.current, target);
}


bool uv_uiwindow_focus_prev(void *me) {
	uiwindow_focus_st w = { 0 };
	uv_uiwindow_st *scope = focus_scope_find(me);
	focus_walk((scope != NULL) ? scope : me, &w);

	// before the first one, wrap around to the last. With nothing focused this
	// also lands on the last, which is what stepping backwards into a form
	// should do.
	uv_uiobject_st *target = (w.prev != NULL) ? w.prev : w.last;
	return focus_move(w.current, target);
}


/// @brief: Climbs to the top of the object tree, which is the display itself.
static uv_uiwindow_st *focus_root(void *me) {
	uv_uiobject_st *obj = me;
	while (obj->parent != NULL) {
		obj = (uv_uiobject_st*) obj->parent;
	}
	return (uv_uiwindow_st*) obj;
}


void uv_uiwindow_set_focus(void *obj) {
	// only one object in a display owns the keyboard, so take it from whoever
	// has it before handing it over
	uv_uiwindow_clear_focus(focus_root(obj));
	uv_uiobject_set_focused(obj, true);
}


void uv_uiwindow_clear_focus(void *me) {
	focus_clear_all(me);
}


uv_uiobject_st *uv_uiwindow_get_focus(void *obj) {
	uiwindow_focus_st w = { 0 };
	focus_walk(focus_root(obj), &w);
	return w.current;
}


void uv_uiwindow_set_focus_scope(void *me, bool value) {
	if (value && !this->focus_scope) {
		uiwindow_focus_st w = { 0 };
		focus_walk(me, &w);
		if (w.current == NULL) {
			uv_uiwindow_clear_focus(focus_root(me));
		}
		else {
			// the focus is in this window already
		}
	}
	else {
	}
	this->focus_scope = value;
}

#endif
