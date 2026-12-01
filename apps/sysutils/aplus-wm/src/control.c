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
 * @brief The control socket: requests that change how the server works, each answered with one UI_CTL_REPLY.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wm.h>


/**
 * @brief Switches the theme, for a UI_CTL_SET_THEME.
 *
 * @param payload The request body.
 * @param size The length of the body.
 * @param reply Receives the answer.
 */
static void wm_control_set_theme(const uint8_t* payload, size_t size, ui_msg_ctl_reply_t* reply) {

    ui_msg_ctl_theme_t msg;

    if (size != sizeof(msg)) {
        reply->status = EINVAL;
        snprintf(reply->text, sizeof(reply->text), "malformed request");
        return;
    }

    memcpy(&msg, payload, sizeof(msg));

    msg.name[sizeof(msg.name) - 1] = '\0';

    if (wm_theme_switch(msg.name, reply->text, sizeof(reply->text)) < 0) {
        reply->status = errno ? errno : EIO;
    }
}


/**
 * @brief Changes theme keys for every theme, for a UI_CTL_SET_OPTIONS.
 *
 * @param payload The request body: one to UI_CTL_OPTIONS_MAX ui_msg_ctl_option_t.
 * @param size The length of the body.
 * @param reply Receives the answer.
 */
static void wm_control_set_options(const uint8_t* payload, size_t size, ui_msg_ctl_reply_t* reply) {

    ui_msg_ctl_option_t options[UI_CTL_OPTIONS_MAX];

    const size_t count = size / sizeof(options[0]);

    if (size % sizeof(options[0]) != 0 || count == 0 || count > UI_CTL_OPTIONS_MAX) {
        reply->status = EINVAL;
        snprintf(reply->text, sizeof(reply->text), "malformed request");
        return;
    }

    memcpy(options, payload, size);

    for (size_t i = 0; i < count; i++) {
        options[i].section[sizeof(options[i].section) - 1] = '\0';
        options[i].key[sizeof(options[i].key) - 1]         = '\0';
        options[i].value[sizeof(options[i].value) - 1]     = '\0';
    }

    if (wm_theme_set_options(options, count, reply->text, sizeof(reply->text)) < 0) {
        reply->status = errno ? errno : EIO;
    }
}


/**
 * @brief Reports the value of one theme key, for a UI_CTL_GET_OPTION.
 *
 * @param payload The request body: one ui_msg_ctl_option_t, whose value is ignored.
 * @param size The length of the body.
 * @param reply Receives the answer.
 */
static void wm_control_get_option(const uint8_t* payload, size_t size, ui_msg_ctl_reply_t* reply) {

    ui_msg_ctl_option_t option;

    if (size != sizeof(option)) {
        reply->status = EINVAL;
        snprintf(reply->text, sizeof(reply->text), "malformed request");
        return;
    }

    memcpy(&option, payload, sizeof(option));

    option.section[sizeof(option.section) - 1] = '\0';
    option.key[sizeof(option.key) - 1]         = '\0';

    if (wm_theme_get_option(option.section, option.key, reply->text, sizeof(reply->text)) < 0) {
        reply->status = errno ? errno : EIO;
    }
}


static void wm_control_session_begin(const wm_client_t* client, const uint8_t* payload, size_t size, ui_msg_ctl_reply_t* reply) {

    ui_msg_ctl_session_t msg;

    if (size != sizeof(msg)) {
        reply->status = EINVAL;
        snprintf(reply->text, sizeof(reply->text), "malformed request");
        return;
    }

    if (client->uid != 0 || client->pid <= 0 || client->pid != wm.session.greeter) {
        reply->status = EPERM;
        snprintf(reply->text, sizeof(reply->text), "only the greeter starts a session");
        return;
    }

    memcpy(&msg, payload, sizeof(msg));

    msg.user[sizeof(msg.user) - 1] = '\0';

    if (wm_session_begin(msg.user, reply->text, sizeof(reply->text)) < 0) {
        reply->status = errno ? errno : EIO;
    }
}


static void wm_control_session_end(const wm_client_t* client, ui_msg_ctl_reply_t* reply) {

    if (!wm_session_active()) {
        reply->status = ESRCH;
        snprintf(reply->text, sizeof(reply->text), "nobody is logged in");
        return;
    }

    if (client->uid != 0 && client->uid != (uint32_t)wm.session.uid) {
        reply->status = EPERM;
        snprintf(reply->text, sizeof(reply->text), "not your session");
        return;
    }

    wm_session_end();
}


static int wm_control_get_clipboard(wm_client_t* client) {

    const size_t length = sizeof(ui_msg_ctl_reply_t) + wm.clipboard.size;

    uint8_t* msg = (uint8_t*)calloc(1, length);

    if (!msg) {
        return -1;
    }

    ui_msg_ctl_reply_t* reply = (ui_msg_ctl_reply_t*)msg;

    snprintf(reply->text, sizeof(reply->text), "%s", wm.clipboard.mime);

    if (wm.clipboard.size) {
        memcpy(msg + sizeof(*reply), wm.clipboard.data, wm.clipboard.size);
    }

    int e = wm_client_queue(client, UI_CTL_REPLY, msg, length);

    free(msg);

    return e;
}


/**
 * @brief Answers one request from a control peer.
 *
 * @param client The peer.
 * @param type One of UI_CTL_*.
 * @param payload The request body.
 * @param size The length of the body.
 * @return 0, or -1 when the answer cannot be queued.
 */
int wm_control_handle(wm_client_t* client, uint16_t type, const uint8_t* payload, size_t size) {

    ui_msg_ctl_reply_t reply;

    memset(&reply, 0, sizeof(reply));

    switch (type) {

        case UI_CTL_SET_THEME:
            wm_control_set_theme(payload, size, &reply);
            break;

        case UI_CTL_GET_THEME:
            snprintf(reply.text, sizeof(reply.text), "%s", wm.theme.client.name);
            break;

        case UI_CTL_SET_OPTIONS:
            wm_control_set_options(payload, size, &reply);
            break;

        case UI_CTL_GET_OPTION:
            wm_control_get_option(payload, size, &reply);
            break;

        case UI_CTL_RELOAD:
            if (wm_theme_reload(reply.text, sizeof(reply.text)) < 0) {
                reply.status = errno ? errno : EIO;
            }
            break;

        case UI_CTL_SCREENSHOT:
            if (wm_screenshot_take(&wm.display, reply.text, sizeof(reply.text)) < 0) {
                reply.status = errno ? errno : EIO;
            }
            break;

        case UI_CTL_SET_CLIPBOARD:
            if (wm_clipboard_set(UI_CLIPBOARD_TEXT, payload, size) < 0) {
                reply.status = errno ? errno : EIO;
            }
            break;

        case UI_CTL_GET_CLIPBOARD:
            return wm_control_get_clipboard(client);

        case UI_CTL_SESSION_BEGIN:
            wm_control_session_begin(client, payload, size, &reply);
            break;

        case UI_CTL_SESSION_END:
            wm_control_session_end(client, &reply);
            break;

        default:
            reply.status = ENOSYS;
            snprintf(reply.text, sizeof(reply.text), "unknown request %#x", type);
            break;
    }

    return wm_client_queue(client, UI_CTL_REPLY, &reply, sizeof(reply));
}
