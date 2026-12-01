/*
 * Author:
 *      Antonino Natale <antonio.natale97@hotmail.com>
 *
 * Copyright (c) 2013-2026 Antonino Natale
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
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <aplus/ulog.h>

#include <wm.h>


static const char* const wm_session_greeter[] = {WM_GREETER_PATH, NULL};


bool wm_session_active(void) {
    return wm.session.active;
}


static void wm_session_redraw(void) {

    const wm_rect_t everything = {0, 0, wm.display.width, wm.display.height};

    wm_taskbar_damage();
    wm_damage(&everything);
}


static void wm_session_prune(void) {

    size_t kept = 0;

    for (size_t i = 0; i < wm.session.pgids_count; i++) {

        if (kill(-wm.session.pgids[i], 0) < 0 && errno == ESRCH) {
            continue;
        }

        wm.session.pgids[kept++] = wm.session.pgids[i];
    }

    wm.session.pgids_count = kept;
}


static void wm_session_signal(int signum) {

    wm_session_prune();

    for (size_t i = 0; i < wm.session.pgids_count; i++) {
        kill(-wm.session.pgids[i], signum);
    }

    for (wm_client_t* client = wm.clients; client; client = client->next) {

        if (client->control || client->pid <= 0 || client->pid == getpid() || client->uid != (uint32_t)wm.session.uid) {
            continue;
        }

        kill(client->pid, signum);
    }
}


static void wm_session_clear(void) {

    wm.session.active = false;
    wm.session.uid    = 0;
    wm.session.gid    = 0;

    wm.session.ngroups     = 0;
    wm.session.pgids_count = 0;

    memset(wm.session.user, 0, sizeof(wm.session.user));
    memset(wm.session.home, 0, sizeof(wm.session.home));
    memset(wm.session.shell, 0, sizeof(wm.session.shell));
    memset(wm.session.groups, 0, sizeof(wm.session.groups));
}


void wm_session_start(void) {

    wm_session_clear();

    wm.session.greeter    = 0;
    wm.session.greeter_at = 0;
    wm.session.ending     = 0;
}


int wm_session_begin(const char* user, char* text, size_t size) {

    if (wm.session.active || wm.session.ending) {

        snprintf(text, size, "a session is already running");
        return errno = EBUSY, -1;
    }


    errno = 0;

    struct passwd* pw = getpwnam(user);

    if (!pw) {

        snprintf(text, size, "no such user: %s", user);
        return errno = ENOENT, -1;
    }

    if (pw->pw_uid == 0) {

        snprintf(text, size, "root cannot log in to the desktop");
        return errno = EPERM, -1;
    }

    if (strlen(pw->pw_name) >= sizeof(wm.session.user)) {

        snprintf(text, size, "user name too long");
        return errno = ENAMETOOLONG, -1;
    }


    int ngroups = WM_SESSION_GROUPS_MAX;

    if (getgrouplist(pw->pw_name, pw->pw_gid, wm.session.groups, &ngroups) < 0) {

        ulog_warnf("%s is in more than %d groups, keeping the first ones", pw->pw_name, WM_SESSION_GROUPS_MAX);

        ngroups = WM_SESSION_GROUPS_MAX;
    }

    wm.session.ngroups = WM_CLAMP(ngroups, 0, WM_SESSION_GROUPS_MAX);
    wm.session.uid     = pw->pw_uid;
    wm.session.gid     = pw->pw_gid;

    snprintf(wm.session.user, sizeof(wm.session.user), "%s", pw->pw_name);
    snprintf(wm.session.home, sizeof(wm.session.home), "%s", pw->pw_dir && pw->pw_dir[0] ? pw->pw_dir : "/");
    snprintf(wm.session.shell, sizeof(wm.session.shell), "%s", pw->pw_shell && pw->pw_shell[0] ? pw->pw_shell : "/bin/sh");

    wm.session.pgids_count = 0;
    wm.session.active      = true;

    ulog_infof("session started for %s (uid %d)", wm.session.user, (int)wm.session.uid);

    snprintf(text, size, "welcome, %s", wm.session.user);

    wm_session_redraw();

    return 0;
}


void wm_session_end(void) {

    if (!wm.session.active || wm.session.ending) {
        return;
    }

    ulog_infof("ending the session of %s", wm.session.user);

    while (wm_taskbar_dismiss()) {
        ;
    }

    for (wm_window_t* win = wm.windows; win; win = win->next) {

        ui_msg_window_t msg = {.window_id = win->id};

        wm_client_queue(win->client, UI_EV_CLOSE, &msg, sizeof(msg));
        wm_client_flush(win->client);
    }

    wm_session_signal(SIGTERM);

    wm.session.active = false;
    wm.session.ending = WM_MAX(ui_anim_now(), 1);

    wm_session_redraw();
}


static bool wm_session_lingers(void) {

    wm_session_prune();

    if (wm.session.pgids_count > 0) {
        return true;
    }

    for (wm_client_t* client = wm.clients; client; client = client->next) {

        if (!client->control && !client->dead && client->uid == (uint32_t)wm.session.uid && client->pid != getpid()) {
            return true;
        }
    }

    return false;
}


int wm_session_tick(uint64_t now) {

    if (wm.session.ending) {

        if (wm_session_lingers() && now - wm.session.ending < WM_SESSION_GRACE_MS) {
            return 100;
        }

        wm_session_signal(SIGKILL);

        for (wm_client_t* client = wm.clients; client; client = client->next) {

            if (!client->control) {
                client->dead = true;
            }
        }

        wm_session_clear();

        wm.session.ending     = 0;
        wm.session.greeter_at = now;

        wm_session_redraw();

        return 0;
    }

    if (wm.session.active) {
        return -1;
    }

    if (wm.session.greeter > 0) {
        return 1000;
    }

    if (now < wm.session.greeter_at) {
        return (int)(wm.session.greeter_at - now);
    }


    const pid_t pid = wm_spawn_root(wm_session_greeter);

    wm.session.greeter    = pid > 0 ? pid : 0;
    wm.session.greeter_at = now + WM_GREETER_RESPAWN_MS;

    if (pid <= 0) {
        ulog_errorf("cannot start %s", WM_GREETER_PATH);
    }

    return 1000;
}


void wm_session_reaped(pid_t pid) {

    if (pid == wm.session.greeter) {

        wm.session.greeter = 0;

        if (!wm.session.active) {
            ulog_warnf("%s exited without logging anyone in", WM_GREETER_PATH);
        }
    }

    if (wm.session.pgids_count > 0) {
        wm_session_prune();
    }
}


void wm_session_track(pid_t pid) {

    if (wm.session.pgids_count >= WM_SESSION_PGIDS_MAX) {
        wm_session_prune();
    }

    if (wm.session.pgids_count >= WM_SESSION_PGIDS_MAX) {

        ulog_warnf("too many session process groups, pid %d will outlive a logout", pid);
        return;
    }

    wm.session.pgids[wm.session.pgids_count++] = pid;
}


static bool wm_session_replaced(const char* entry) {

    static const char* const names[] = {"HOME=", "USER=", "LOGNAME=", "SHELL=", "PATH=", "MAIL="};

    for (size_t i = 0; i < WM_ARRAY_COUNT(names); i++) {

        if (strncmp(entry, names[i], strlen(names[i])) == 0) {
            return true;
        }
    }

    return false;
}


char** wm_session_environ(void) {

    if (!wm.session.active) {
        return NULL;
    }


    size_t count = 0;

    while (environ && environ[count]) {
        count++;
    }

    char** envp = (char**)calloc(count + 6, sizeof(char*));

    if (!envp) {
        return NULL;
    }


    const char* const fmt[] = {"HOME=%s", "USER=%s", "LOGNAME=%s", "SHELL=%s", "PATH=%s"};
    const char* const val[] = {wm.session.home, wm.session.user, wm.session.user, wm.session.shell, WM_SESSION_PATH};

    size_t n = 0;

    for (; n < WM_ARRAY_COUNT(fmt); n++) {

        if (asprintf(&envp[n], fmt[n], val[n]) < 0) {

            envp[n] = NULL;

            wm_session_free_environ(envp);
            return NULL;
        }
    }

    for (size_t i = 0; i < count; i++) {

        if (!wm_session_replaced(environ[i])) {
            envp[n++] = environ[i];
        }
    }

    envp[n] = NULL;

    return envp;
}


void wm_session_free_environ(char** envp) {

    if (!envp) {
        return;
    }

    for (size_t i = 0; i < 5 && envp[i]; i++) {
        free(envp[i]);
    }

    free(envp);
}


void wm_session_enter(void) {

    setpgid(0, 0);

    if (setgroups((size_t)wm.session.ngroups, wm.session.groups) < 0) {
        _exit(126);
    }

    if (setgid(wm.session.gid) < 0 || setuid(wm.session.uid) < 0) {
        _exit(126);
    }

    if (wm.session.uid != 0 && (getuid() == 0 || geteuid() == 0 || getegid() != wm.session.gid)) {
        _exit(126);
    }

    if (chdir(wm.session.home) < 0 && chdir("/") < 0) {
        _exit(126);
    }
}
