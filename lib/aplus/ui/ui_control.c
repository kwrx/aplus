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

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <aplus/ui-control.h>


int ui_control_request_data(const char* path, uint16_t type, const void* payload, size_t size, ui_msg_ctl_reply_t* reply, void** data, size_t* data_size) {

    if (!reply || (data && !data_size)) {
        errno = EINVAL;
        return -1;
    }

    if (data) {
        *data      = NULL;
        *data_size = 0;
    }

    if (!path) {
        path = UI_CONTROL_SOCKET;
    }


    struct sockaddr_un addr;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;

    if (strlen(path) >= sizeof(addr.sun_path)) {
        errno = ENAMETOOLONG;
        return -1;
    }

    strcpy(addr.sun_path, path);


    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd < 0) {
        return -1;
    }

    if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0 || ui_send_msg(fd, type, payload, size) < 0) {
        close(fd);
        return -1;
    }


    ui_msg_header_t hdr;

    if (ui_recv_all(fd, &hdr, sizeof(hdr)) < 0) {
        close(fd);
        return -1;
    }

    if (hdr.type != UI_CTL_REPLY || hdr.length < sizeof(*reply)) {
        close(fd);
        errno = EPROTO;
        return -1;
    }

    const size_t extra = hdr.length - sizeof(*reply);

    if ((!data && extra) || extra > UI_MSG_PAYLOAD_MAX) {
        close(fd);
        errno = EPROTO;
        return -1;
    }

    if (ui_recv_all(fd, reply, sizeof(*reply)) < 0) {
        close(fd);
        return -1;
    }

    reply->text[sizeof(reply->text) - 1] = '\0';


    if (extra) {

        void* buf = malloc(extra);

        if (!buf) {
            close(fd);
            return -1;
        }

        if (ui_recv_all(fd, buf, extra) < 0) {
            free(buf);
            close(fd);
            return -1;
        }

        *data      = buf;
        *data_size = extra;
    }

    close(fd);

    return 0;
}


int ui_control_request(const char* path, uint16_t type, const void* payload, size_t size, ui_msg_ctl_reply_t* reply) {
    return ui_control_request_data(path, type, payload, size, reply, NULL, NULL);
}


int ui_control_set_theme(const char* name, ui_msg_ctl_reply_t* reply) {

    if (!name || strlen(name) >= UI_THEME_NAME_MAX) {
        errno = EINVAL;
        return -1;
    }


    ui_msg_ctl_theme_t msg;
    ui_msg_ctl_reply_t answer;

    memset(&msg, 0, sizeof(msg));
    strcpy(msg.name, name);

    if (ui_control_request(NULL, UI_CTL_SET_THEME, &msg, sizeof(msg), reply ? reply : &answer) < 0) {
        return -1;
    }

    const int32_t status = reply ? reply->status : answer.status;

    if (status) {
        errno = status;
        return -1;
    }

    return 0;
}


int ui_control_set_options(const ui_msg_ctl_option_t* options, size_t count, ui_msg_ctl_reply_t* reply) {

    if (!options || count == 0 || count > UI_CTL_OPTIONS_MAX) {
        errno = EINVAL;
        return -1;
    }


    ui_msg_ctl_reply_t answer;

    if (ui_control_request(NULL, UI_CTL_SET_OPTIONS, options, count * sizeof(*options), reply ? reply : &answer) < 0) {
        return -1;
    }

    const int32_t status = reply ? reply->status : answer.status;

    if (status) {
        errno = status;
        return -1;
    }

    return 0;
}


int ui_control_get_option(const char* section, const char* key, char* out, size_t size) {

    if (!section || !key || !out || strlen(section) >= UI_CTL_SECTION_MAX || strlen(key) >= UI_CTL_KEY_MAX) {
        errno = EINVAL;
        return -1;
    }


    ui_msg_ctl_option_t option;
    ui_msg_ctl_reply_t reply;

    memset(&option, 0, sizeof(option));
    strcpy(option.section, section);
    strcpy(option.key, key);

    if (ui_control_request(NULL, UI_CTL_GET_OPTION, &option, sizeof(option), &reply) < 0) {
        return -1;
    }

    if (reply.status) {
        errno = reply.status;
        return -1;
    }

    snprintf(out, size, "%s", reply.text);

    return 0;
}


static int ui_control_status(uint16_t type, const void* payload, size_t size, ui_msg_ctl_reply_t* reply) {

    ui_msg_ctl_reply_t answer;

    if (!reply) {
        reply = &answer;
    }

    if (ui_control_request(NULL, type, payload, size, reply) < 0) {
        return -1;
    }

    if (reply->status) {
        errno = reply->status;
        return -1;
    }

    return 0;
}


int ui_control_session_begin(const char* user, ui_msg_ctl_reply_t* reply) {

    if (!user || user[0] == '\0' || strlen(user) >= UI_CTL_USER_MAX) {
        errno = EINVAL;
        return -1;
    }


    ui_msg_ctl_session_t msg;

    memset(&msg, 0, sizeof(msg));
    strcpy(msg.user, user);

    return ui_control_status(UI_CTL_SESSION_BEGIN, &msg, sizeof(msg), reply);
}


int ui_control_session_end(ui_msg_ctl_reply_t* reply) {

    return ui_control_status(UI_CTL_SESSION_END, NULL, 0, reply);
}
