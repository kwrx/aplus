/*
 * Author:
 *      Antonino Natale <antonio.natale97@hotmail.com>
 *
 * Copyright (c) 2013-2019 Antonino Natale
 *
 *
 * This file is part of aplus.
 *
 * aplus is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * aplus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with aplus.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * @brief One line of editable text, and the only widget that reads a keymap.
 */

#include <string.h>

#include <aplus/input.h>

#include "ui_widget_internal.h"


/**
 * @brief How far the text sits inside the well, at the left and at the right.
 */
#define UI_ENTRY_PADDING 10

/**
 * @brief How wide the caret is drawn.
 */
#define UI_ENTRY_CARET_WIDTH 2

/**
 * @brief How long the caret spends shown, and then hidden, in milliseconds.
 */
#define UI_ENTRY_BLINK_MS 530

/**
 * @brief How tall the caret is against the font size, and how wide the focus ring is drawn.
 */
#define UI_ENTRY_CARET_HEIGHT 1.35
#define UI_ENTRY_RING_WIDTH   2.0


static void ui_entry_draw(ui_widget_t* widget, cairo_t* cr);
static bool ui_entry_on_press(ui_widget_t* widget, int x, int y);
static bool ui_entry_on_key(ui_widget_t* widget, uint16_t vkey, bool down);
static bool ui_entry_on_focus(ui_widget_t* widget, bool focused);
static int ui_entry_tick(ui_widget_t* widget, uint64_t now);
static void ui_entry_restyle(ui_widget_t* widget);
static void ui_entry_on_destroy(ui_widget_t* widget);


static const ui_widget_ops_t ui_entry_ops = {

    .draw     = ui_entry_draw,
    .on_press = ui_entry_on_press,
    .on_key   = ui_entry_on_key,
    .on_focus = ui_entry_on_focus,
    .tick     = ui_entry_tick,
    .restyle  = ui_entry_restyle,
    .destroy  = ui_entry_on_destroy,
};


ui_widget_t* ui_entry_create(ui_view_t* view, const char* placeholder) {

    ui_widget_t* widget = ui_widget_new(view, UI_WIDGET_ENTRY, &ui_entry_ops, true);

    if (!widget) {
        return NULL;
    }

    widget->cursor       = UI_CURSOR_TEXT;
    widget->entry.weight = UI_FONT_REGULAR;
    widget->entry.size   = widget->theme->font_size;

    if (placeholder) {
        strncpy(widget->entry.placeholder, placeholder, sizeof(widget->entry.placeholder) - 1);
    }

    return widget;
}


/**
 * @brief Reports the font an entry draws with.
 *
 * @param widget The entry.
 * @return The path of the font file.
 */
static const char* ui_entry_font(const ui_widget_t* widget) {

    return ui_draw_font(widget->theme, widget->entry.weight);
}


/**
 * @brief Reports where the text is drawn: the well less its padding at the sides, and less the focus ring above and below.
 *
 * @param widget The entry.
 * @return The rectangle.
 */
static ui_rect_t ui_entry_text_rect(const ui_widget_t* widget) {

    const int ring = (int)UI_ENTRY_RING_WIDTH;

    ui_rect_t rect = {

        .x      = widget->rect.x + UI_ENTRY_PADDING,
        .y      = widget->rect.y + ring,
        .width  = widget->rect.width - UI_ENTRY_PADDING * 2,
        .height = widget->rect.height - ring * 2,
    };

    if (rect.width < 0) {
        rect.width = 0;
    }

    if (rect.height < 0) {
        rect.height = 0;
    }

    return rect;
}


/**
 * @brief Reports how wide the text is up to a byte offset.
 *
 * @param widget The entry.
 * @param offset How far into the text to measure.
 * @return The width in pixels.
 */
static const char* ui_entry_shown(const ui_widget_t* widget, size_t offset, char* out, size_t size) {

    if (offset >= UI_ENTRY_TEXT_MAX) {
        offset = UI_ENTRY_TEXT_MAX - 1;
    }

    if (!widget->entry.secret) {

        memcpy(out, widget->entry.text, offset);

        out[offset] = '\0';

        return out;
    }


    static const char bullet[] = "\xE2\x80\xA2";

    size_t length = 0;

    for (size_t i = 0; i < offset && widget->entry.text[i] != '\0'; i++) {

        if (((unsigned char)widget->entry.text[i] & 0xC0) == 0x80) {
            continue;
        }

        if (length + sizeof(bullet) > size) {
            break;
        }

        memcpy(out + length, bullet, sizeof(bullet) - 1);

        length += sizeof(bullet) - 1;
    }

    out[length] = '\0';

    return out;
}


static double ui_entry_width_to(const ui_widget_t* widget, size_t offset) {

    char head[UI_ENTRY_TEXT_MAX * 3];

    return ui_draw_text_width(ui_entry_shown(widget, offset, head, sizeof(head)), ui_entry_font(widget), widget->entry.size);
}


/**
 * @brief Puts the caret back in view: scrolls the least that brings it into the field, and shows it.
 *
 * Every path that moves the caret or changes the text comes through here, which is also
 * where the blink has to start over: a caret hidden by its own cycle just as a key lands
 * reads as a dropped keystroke.
 *
 * @param widget The entry.
 */
static void ui_entry_reveal_caret(ui_widget_t* widget) {

    widget->entry.caret_on = true;
    widget->entry.caret_at = ui_anim_now();


    const ui_rect_t text = ui_entry_text_rect(widget);

    if (text.width <= 0) {

        widget->entry.scroll = 0;
        return;
    }


    const int caret = (int)ui_entry_width_to(widget, widget->entry.caret);
    const int full  = (int)ui_entry_width_to(widget, strlen(widget->entry.text));

    if (caret - widget->entry.scroll > text.width - UI_ENTRY_CARET_WIDTH) {
        widget->entry.scroll = caret - text.width + UI_ENTRY_CARET_WIDTH;
    }

    if (caret - widget->entry.scroll < 0) {
        widget->entry.scroll = caret;
    }

    if (widget->entry.scroll > full - text.width) {
        widget->entry.scroll = full - text.width;
    }

    if (widget->entry.scroll < 0) {
        widget->entry.scroll = 0;
    }
}


/**
 * @brief Reports the offset of the character before one, stepping over a UTF-8 sequence whole.
 *
 * @param widget The entry.
 * @param offset Where to step back from.
 * @return The offset of the previous character, or the same one at the start of the text.
 */
static size_t ui_entry_prev(const ui_widget_t* widget, size_t offset) {

    while (offset > 0) {

        offset--;

        if (((unsigned char)widget->entry.text[offset] & 0xC0) != 0x80) {
            break;
        }
    }

    return offset;
}


/**
 * @brief Reports the offset of the character after one, stepping over a UTF-8 sequence whole.
 *
 * @param widget The entry.
 * @param offset Where to step forward from.
 * @return The offset of the next character, or the end of the text.
 */
static size_t ui_entry_next(const ui_widget_t* widget, size_t offset) {

    const size_t length = strlen(widget->entry.text);

    while (offset < length) {

        offset++;

        if (offset >= length || ((unsigned char)widget->entry.text[offset] & 0xC0) != 0x80) {
            break;
        }
    }

    return offset;
}


/**
 * @brief Runs the change callback, which is where a search field refilters.
 *
 * @param widget The entry.
 */
static void ui_entry_changed(ui_widget_t* widget) {

    ui_entry_reveal_caret(widget);
    ui_widget_invalidate(widget);

    if (widget->entry.on_change) {
        widget->entry.on_change(widget, widget->entry.on_change_user);
    }
}


/**
 * @brief Inserts text at the caret, dropping the control bytes a keymap also produces.
 *
 * @param widget The entry.
 * @param text The bytes to insert.
 * @param size How many of them there are.
 * @return true when anything was inserted.
 */
static bool ui_entry_insert(ui_widget_t* widget, const char* text, size_t size) {

    char clean[8];
    size_t taken = 0;

    for (size_t i = 0; i < size && taken < sizeof(clean); i++) {

        const unsigned char byte = (unsigned char)text[i];

        if (byte >= 0x20 && byte != 0x7F) {
            clean[taken++] = text[i];
        }
    }

    if (taken == 0) {
        return false;
    }


    const size_t length = strlen(widget->entry.text);

    if (length + taken >= sizeof(widget->entry.text)) {
        return false;
    }

    memmove(widget->entry.text + widget->entry.caret + taken, widget->entry.text + widget->entry.caret, length - widget->entry.caret + 1);
    memcpy(widget->entry.text + widget->entry.caret, clean, taken);

    widget->entry.caret += taken;

    ui_entry_changed(widget);

    return true;
}


/**
 * @brief Removes the text between two offsets.
 *
 * @param widget The entry.
 * @param from The first byte to remove.
 * @param to One past the last.
 * @return true when anything was removed.
 */
static bool ui_entry_erase(ui_widget_t* widget, size_t from, size_t to) {

    if (from >= to) {
        return false;
    }

    memmove(widget->entry.text + from, widget->entry.text + to, strlen(widget->entry.text) - to + 1);

    widget->entry.caret = from;

    ui_entry_changed(widget);

    return true;
}


/**
 * @brief Reports the entry's keymap, loading it the first time it is asked for.
 *
 * @param widget The entry.
 * @return The keymap, or NULL when there is none to be had.
 */
static ui_keymap_t* ui_entry_keymap(ui_widget_t* widget) {

    if (!widget->entry.keymap_tried) {

        widget->entry.keymap_tried = true;
        widget->entry.keymap       = ui_keymap_open(NULL);
    }

    return widget->entry.keymap;
}


void ui_entry_set_text(ui_widget_t* widget, const char* text) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return;
    }


    char next[UI_ENTRY_TEXT_MAX] = {0};

    if (text) {
        strncpy(next, text, sizeof(next) - 1);
    }

    if (strcmp(next, widget->entry.text) == 0) {
        return;
    }

    memcpy(widget->entry.text, next, sizeof(next));

    widget->entry.caret = strlen(widget->entry.text);

    ui_entry_reveal_caret(widget);
    ui_widget_invalidate(widget);
}


const char* ui_entry_text(const ui_widget_t* widget) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return NULL;
    }

    return widget->entry.text;
}


void ui_entry_set_placeholder(ui_widget_t* widget, const char* text) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return;
    }


    char next[UI_LABEL_TEXT_MAX] = {0};

    if (text) {
        strncpy(next, text, sizeof(next) - 1);
    }

    if (strcmp(next, widget->entry.placeholder) == 0) {
        return;
    }

    memcpy(widget->entry.placeholder, next, sizeof(next));

    ui_widget_invalidate(widget);
}


void ui_entry_set_font(ui_widget_t* widget, ui_font_weight_t weight, double size) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return;
    }

    widget->entry.weight   = weight;
    widget->entry.size     = size > 0.0 ? size : widget->theme->font_size;
    widget->entry.size_set = size > 0.0;

    ui_entry_reveal_caret(widget);
    ui_widget_invalidate(widget);
}


void ui_entry_set_secret(ui_widget_t* widget, bool secret) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return;
    }

    widget->entry.secret = secret;

    ui_entry_reveal_caret(widget);
    ui_widget_invalidate(widget);
}


void ui_entry_clear(ui_widget_t* widget) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return;
    }

    explicit_bzero(widget->entry.text, sizeof(widget->entry.text));

    widget->entry.caret  = 0;
    widget->entry.scroll = 0;

    ui_entry_reveal_caret(widget);
    ui_widget_invalidate(widget);
}


/**
 * @brief Follows the theme's font size, unless the app named one, and scrolls the caret back into view at it.
 *
 * @param widget The entry.
 */
static void ui_entry_restyle(ui_widget_t* widget) {

    if (widget->entry.size_set) {
        return;
    }

    widget->entry.size = widget->theme->font_size;

    ui_entry_reveal_caret(widget);
}


void ui_entry_on_change(ui_widget_t* widget, ui_action_fn fn, void* user) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return;
    }

    widget->entry.on_change      = fn;
    widget->entry.on_change_user = user;
}


void ui_entry_on_submit(ui_widget_t* widget, ui_action_fn fn, void* user) {

    if (!ui_widget_is(widget, UI_WIDGET_ENTRY)) {
        return;
    }

    widget->entry.on_submit      = fn;
    widget->entry.on_submit_user = user;
}


static void ui_entry_draw(ui_widget_t* widget, cairo_t* cr) {

    const ui_theme_t* theme = widget->theme;

    const double radius = theme->corner_radius;


    ui_draw_rounded_rect(cr, widget->rect, radius);
    ui_draw_set_color(cr, theme->surface_sunken);
    cairo_fill(cr);


    const ui_rect_t text = ui_entry_text_rect(widget);

    const bool empty = widget->entry.text[0] == '\0';

    ui_color_t color = empty ? theme->text_muted : theme->text;

    if (!widget->enabled) {
        color = ui_draw_dim(color, theme);
    }


    cairo_save(cr);

    cairo_rectangle(cr, text.x, text.y, text.width, text.height);
    cairo_clip(cr);


    const ui_rect_t scrolled = {text.x - widget->entry.scroll, text.y, text.width + widget->entry.scroll, text.height};

    char shown[UI_ENTRY_TEXT_MAX * 3];

    ui_draw_text(cr, scrolled, empty ? widget->entry.placeholder : ui_entry_shown(widget, strlen(widget->entry.text), shown, sizeof(shown)), ui_entry_font(widget), widget->entry.size, color, UI_ALIGN_LEFT);

    explicit_bzero(shown, sizeof(shown));


    if (widget->entry.focused && widget->entry.caret_on && widget->enabled && widget->view->active) {

        const int caret = text.x + (int)ui_entry_width_to(widget, widget->entry.caret) - widget->entry.scroll;

        double height = widget->entry.size * UI_ENTRY_CARET_HEIGHT;

        if (height > text.height) {
            height = text.height;
        }

        ui_draw_rounded_rect_d(cr, caret, text.y + (text.height - height) / 2.0, UI_ENTRY_CARET_WIDTH, height, UI_ENTRY_CARET_WIDTH / 2.0);
        ui_draw_set_color(cr, theme->text);
        cairo_fill(cr);
    }

    cairo_restore(cr);


    ui_draw_rounded_rect_d(cr, widget->rect.x + 0.5, widget->rect.y + 0.5, widget->rect.width - 1.0, widget->rect.height - 1.0, radius);
    ui_draw_set_color(cr, theme->border);

    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);


    const double focus = widget->enabled ? ui_widget_anim(widget, &widget->entry.focus_anim) : 0.0;

    if (focus > 0.0) {

        const double inset = UI_ENTRY_RING_WIDTH / 2.0;

        ui_draw_rounded_rect_d(cr, widget->rect.x + inset, widget->rect.y + inset, widget->rect.width - UI_ENTRY_RING_WIDTH, widget->rect.height - UI_ENTRY_RING_WIDTH, radius - inset);
        ui_draw_set_color(cr, ui_color_alpha(theme->focus_ring, focus));

        cairo_set_line_width(cr, UI_ENTRY_RING_WIDTH);
        cairo_stroke(cr);
    }
}


static bool ui_entry_on_press(ui_widget_t* widget, int x, int y) {

    (void)y;

    const ui_rect_t text = ui_entry_text_rect(widget);

    const int target = x - text.x + widget->entry.scroll;

    const size_t length = strlen(widget->entry.text);

    size_t caret = 0;
    size_t lo    = 1;
    size_t hi    = length;

    while (lo <= hi) {

        const size_t mid = lo + (hi - lo) / 2;

        size_t at = mid;

        while (at > 0 && ((unsigned char)widget->entry.text[at] & 0xC0) == 0x80) {
            at--;
        }

        if (ui_entry_width_to(widget, at) <= (double)target) {
            caret = at > caret ? at : caret;
            lo    = mid + 1;
        } else {
            hi = mid - 1;
        }
    }

    widget->entry.caret = caret;

    ui_entry_reveal_caret(widget);

    return true;
}


static bool ui_entry_on_key(ui_widget_t* widget, uint16_t vkey, bool down) {

    char produced[8];

    const size_t size = ui_keymap_translate(ui_entry_keymap(widget), vkey, down, produced, sizeof(produced));

    if (!down) {
        return false;
    }


    switch (vkey) {

        case KEY_BACKSPACE:
            ui_entry_erase(widget, ui_entry_prev(widget, widget->entry.caret), widget->entry.caret);
            return true;

        case KEY_DELETE:
            ui_entry_erase(widget, widget->entry.caret, ui_entry_next(widget, widget->entry.caret));
            return true;

        case KEY_LEFT:
            widget->entry.caret = ui_entry_prev(widget, widget->entry.caret);
            ui_entry_reveal_caret(widget);
            ui_widget_invalidate(widget);
            return true;

        case KEY_RIGHT:
            widget->entry.caret = ui_entry_next(widget, widget->entry.caret);
            ui_entry_reveal_caret(widget);
            ui_widget_invalidate(widget);
            return true;

        case KEY_HOME:
            widget->entry.caret = 0;
            ui_entry_reveal_caret(widget);
            ui_widget_invalidate(widget);
            return true;

        case KEY_END:
            widget->entry.caret = strlen(widget->entry.text);
            ui_entry_reveal_caret(widget);
            ui_widget_invalidate(widget);
            return true;

        case KEY_ENTER:
        case KEY_KPENTER:

            if (widget->entry.on_submit) {
                widget->entry.on_submit(widget, widget->entry.on_submit_user);
            }

            return true;

        case KEY_ESC:
        case KEY_TAB:
        case KEY_UP:
        case KEY_DOWN:
        case KEY_PAGEUP:
        case KEY_PAGEDOWN:
            return false;

        default:
            break;
    }

    return ui_entry_insert(widget, produced, size);
}


static bool ui_entry_on_focus(ui_widget_t* widget, bool focused) {

    if (widget->entry.focused == focused) {
        return false;
    }

    widget->entry.focused = focused;

    ui_anim_to(&widget->entry.focus_anim, focused ? 1.0 : 0.0, UI_MOTION_FAST, ui_anim_now());

    if (focused) {
        ui_entry_reveal_caret(widget);
    } else {
        ui_keymap_reset(widget->entry.keymap);
    }

    return true;
}


static ui_rect_t ui_entry_caret_rect(ui_widget_t* widget) {

    const ui_rect_t text = ui_entry_text_rect(widget);

    const int caret = text.x + (int)ui_entry_width_to(widget, widget->entry.caret) - widget->entry.scroll;

    return (ui_rect_t){caret - 1, text.y, (int)UI_ENTRY_CARET_WIDTH + 3, text.height};
}


/**
 * @brief Blinks the caret, and keeps painting while the focus ring fades in or out.
 *
 * @param widget The entry.
 * @param now The loop's reading of the monotonic clock, in milliseconds.
 * @return How long until the next frame, or -1 when there is nothing to animate.
 */
static int ui_entry_tick(ui_widget_t* widget, uint64_t now) {

    if (ui_widget_animating(widget, &widget->entry.focus_anim)) {

        ui_widget_invalidate(widget);

        return UI_ANIM_FRAME_MS;
    }

    if (!widget->entry.focused || !widget->enabled || !widget->view->active) {
        return -1;
    }


    uint64_t elapsed = now - widget->entry.caret_at;

    if (elapsed >= UI_ENTRY_BLINK_MS) {

        widget->entry.caret_on = !widget->entry.caret_on;
        widget->entry.caret_at = now;

        elapsed = 0;

        ui_widget_invalidate_rect(widget, ui_entry_caret_rect(widget));
    }

    return (int)(UI_ENTRY_BLINK_MS - elapsed);
}


static void ui_entry_on_destroy(ui_widget_t* widget) {

    if (widget->entry.secret) {
        explicit_bzero(widget->entry.text, sizeof(widget->entry.text));
    }

    ui_keymap_close(widget->entry.keymap);

    widget->entry.keymap = NULL;
}
