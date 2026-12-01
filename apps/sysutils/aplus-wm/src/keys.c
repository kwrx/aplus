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
 * @brief Global keybindings, caught before the key reaches the focused window.
 *
 * The bindings are on raw key codes, so a binding is a physical key rather than a letter.
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <aplus/input.h>
#include <aplus/ulog.h>

#include <wm.h>


static const char* const wm_command_terminal[] = {"/usr/bin/aplus-terminal", NULL};
static const char* const wm_command_explorer[] = {"/usr/bin/aplus-explorer", NULL};
static const char* const wm_command_settings[] = {"/usr/bin/aplus-settings", NULL};
static const char* const wm_command_launcher[] = {WM_LAUNCHER_PATH, NULL};


typedef enum {

    WM_ACTION_SPAWN,
    WM_ACTION_CLOSE,
    WM_ACTION_KILL,
    WM_ACTION_CYCLE_NEXT,
    WM_ACTION_CYCLE_PREV,
    WM_ACTION_MAXIMIZE,
    WM_ACTION_RESTORE_OR_MINIMIZE,
    WM_ACTION_SNAP_LEFT,
    WM_ACTION_SNAP_RIGHT,
    WM_ACTION_SHOW_DESKTOP,
    WM_ACTION_ACTIVATE,
    WM_ACTION_SESSION,
    WM_ACTION_SCREENSHOT,

} wm_action_t;


/**
 * @brief The bindings, each matching on the exact set of modifiers held; a lone tap of Super toggles the drawer.
 */
static const struct {

    uint16_t modifiers;
    uint16_t vkey;

    wm_action_t action;
    const char* const* argv;
    size_t index;

} wm_bindings[] = {

    {WM_MOD_SUPER,                KEY_SPACE,   WM_ACTION_SPAWN,               wm_command_launcher, 0},
    {WM_MOD_SUPER,                KEY_ENTER,   WM_ACTION_SPAWN,               wm_command_terminal, 0},
    {WM_MOD_SUPER,                KEY_KPENTER, WM_ACTION_SPAWN,               wm_command_terminal, 0},
    {WM_MOD_SUPER,                KEY_E,       WM_ACTION_SPAWN,               wm_command_explorer, 0},
    {WM_MOD_SUPER,                KEY_I,       WM_ACTION_SPAWN,               wm_command_settings, 0},
    {WM_MOD_SUPER,                KEY_Q,       WM_ACTION_CLOSE,               NULL,                0},
    {WM_MOD_SUPER | WM_MOD_SHIFT, KEY_Q,       WM_ACTION_KILL,                NULL,                0},
    {WM_MOD_ALT,                  KEY_TAB,     WM_ACTION_CYCLE_NEXT,          NULL,                0},
    {WM_MOD_ALT | WM_MOD_SHIFT,   KEY_TAB,     WM_ACTION_CYCLE_PREV,          NULL,                0},
    {WM_MOD_SUPER,                KEY_TAB,     WM_ACTION_CYCLE_NEXT,          NULL,                0},
    {WM_MOD_SUPER | WM_MOD_SHIFT, KEY_TAB,     WM_ACTION_CYCLE_PREV,          NULL,                0},
    {WM_MOD_SUPER,                KEY_UP,      WM_ACTION_MAXIMIZE,            NULL,                0},
    {WM_MOD_SUPER,                KEY_DOWN,    WM_ACTION_RESTORE_OR_MINIMIZE, NULL,                0},
    {WM_MOD_SUPER,                KEY_LEFT,    WM_ACTION_SNAP_LEFT,           NULL,                0},
    {WM_MOD_SUPER,                KEY_RIGHT,   WM_ACTION_SNAP_RIGHT,          NULL,                0},
    {WM_MOD_SUPER,                KEY_D,       WM_ACTION_SHOW_DESKTOP,        NULL,                0},
    {WM_MOD_SUPER,                KEY_ESC,     WM_ACTION_SESSION,             NULL,                0},
    {WM_MOD_SUPER,                KEY_1,       WM_ACTION_ACTIVATE,            NULL,                0},
    {WM_MOD_SUPER,                KEY_2,       WM_ACTION_ACTIVATE,            NULL,                1},
    {WM_MOD_SUPER,                KEY_3,       WM_ACTION_ACTIVATE,            NULL,                2},
    {WM_MOD_SUPER,                KEY_4,       WM_ACTION_ACTIVATE,            NULL,                3},
    {WM_MOD_SUPER,                KEY_5,       WM_ACTION_ACTIVATE,            NULL,                4},
    {WM_MOD_SUPER,                KEY_6,       WM_ACTION_ACTIVATE,            NULL,                5},
    {WM_MOD_SUPER,                KEY_7,       WM_ACTION_ACTIVATE,            NULL,                6},
    {WM_MOD_SUPER,                KEY_8,       WM_ACTION_ACTIVATE,            NULL,                7},
    {WM_MOD_SUPER,                KEY_9,       WM_ACTION_ACTIVATE,            NULL,                8},
    {WM_MOD_SUPER,                KEY_P,       WM_ACTION_SCREENSHOT,          NULL,                0},
    {0,                           KEY_SYSRQ,   WM_ACTION_SCREENSHOT,          NULL,                0},
};


/**
 * @brief One bit per key code, set for a key whose press a binding consumed, so its release is consumed too.
 */
static uint32_t wm_swallowed[(KEY_CNT + 31) / 32] = {0};


static uint16_t wm_modifier_of(uint16_t vkey) {

    switch (vkey) {

        case KEY_LEFTSHIFT:
        case KEY_RIGHTSHIFT:
            return WM_MOD_SHIFT;

        case KEY_LEFTCTRL:
        case KEY_RIGHTCTRL:
            return WM_MOD_CTRL;

        case KEY_LEFTALT:
        case KEY_RIGHTALT:
            return WM_MOD_ALT;

        case KEY_LEFTMETA:
        case KEY_RIGHTMETA:
            return WM_MOD_SUPER;

        default:
            return 0;
    }
}


/**
 * @brief Starts a program as a child of the server, which reaps it in wm_keys_reap(); the launcher from WM_LAUNCHER_COPY when it is there.
 *
 * @param argv The program and its arguments, NULL terminated.
 */
static pid_t wm_spawn_process(const char* const* argv, bool user) {

    char** envp = user ? wm_session_environ() : environ;

    if (!envp) {

        ulog_errorf("cannot build the session environment for %s", argv[0]);
        return -1;
    }

    pid_t pid = fork();

    if (pid < 0) {

        ulog_errorf("fork() failed: %s", strerror(errno));

        if (user) {
            wm_session_free_environ(envp);
        }

        return -1;
    }

    if (pid > 0) {

        if (user) {
            setpgid(pid, pid);
            wm_session_track(pid);
            wm_session_free_environ(envp);
        }

        ulog_debugf("spawned %s as pid %d", argv[0], pid);
        return pid;
    }


    for (int fd = STDERR_FILENO + 1; fd < CONFIG_OPEN_MAX; fd++) {
        close(fd);
    }

    signal(SIGPIPE, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);

    if (user) {
        wm_session_enter();
    }

    if (strcmp(argv[0], WM_LAUNCHER_PATH) == 0) {
        execve(WM_LAUNCHER_COPY, (char* const*)argv, envp);
    }

    execve(argv[0], (char* const*)argv, envp);

    _exit(127);
}


void wm_spawn(const char* const* argv) {

    if (!wm_session_active()) {

        ulog_warnf("nobody is logged in, not starting %s", argv[0]);
        return;
    }

    wm_spawn_process(argv, true);
}


pid_t wm_spawn_root(const char* const* argv) {

    return wm_spawn_process(argv, false);
}


/**
 * @brief Copies the launcher into WM_CACHE_PATH under another name, renaming it into place once it is whole.
 *
 * @param arg Unused.
 * @return NULL.
 */
static void* wm_launcher_copy_thread(void* arg) {

    (void)arg;

    static char buffer[64 * 1024];

    if (mkdir(WM_CACHE_PATH, 0755) < 0 && errno != EEXIST) {
        ulog_warnf("cannot create %s, starting the launcher from the disk instead: %s", WM_CACHE_PATH, strerror(errno));
        return NULL;
    }

    const int in  = open(WM_LAUNCHER_PATH, O_RDONLY);
    const int out = in < 0 ? -1 : open(WM_LAUNCHER_COPY ".part", O_WRONLY | O_CREAT | O_TRUNC, 0755);

    ssize_t got = -1;

    while (out >= 0 && (got = read(in, buffer, sizeof(buffer))) > 0) {

        if (ui_send_all(out, buffer, (size_t)got) < 0) {
            got = -1;
            break;
        }
    }

    if (in >= 0) {
        close(in);
    }

    if (out >= 0) {
        close(out);
    }

    if (got != 0 || rename(WM_LAUNCHER_COPY ".part", WM_LAUNCHER_COPY) < 0) {

        ulog_warnf("cannot copy %s to %s, starting it from the disk instead: %s", WM_LAUNCHER_PATH, WM_LAUNCHER_COPY, strerror(errno));

        unlink(WM_LAUNCHER_COPY ".part");
    }

    return NULL;
}


/**
 * @brief Starts copying the launcher to the tmpfs in the background, which wm_spawn() then prefers.
 */
void wm_launcher_copy(void) {

    pthread_t thread;

    if (pthread_create(&thread, NULL, wm_launcher_copy_thread, NULL) != 0) {
        return;
    }

    pthread_detach(thread);
}


/**
 * @brief The window order Alt+Tab walks, held from the first Tab until Alt comes up.
 *
 * Ids rather than pointers, so a window closed mid-walk is skipped.
 */

#define WM_CYCLE_MAX 64

static struct {

    bool active;

    size_t count;
    size_t index;

    uint32_t ids[WM_CYCLE_MAX];

} wm_cycle;


/**
 * @brief Takes the stacking order as it stands, anchored on the focused window, leaving out the minimised ones.
 */
static void wm_cycle_begin(void) {

    wm_cycle.count = 0;
    wm_cycle.index = 0;

    for (wm_window_t* win = wm.windows; win && wm_cycle.count < WM_CYCLE_MAX; win = win->next) {

        if (win->minimized) {
            continue;
        }

        if (win == wm.focused) {
            wm_cycle.index = wm_cycle.count;
        }

        wm_cycle.ids[wm_cycle.count++] = win->id;
    }

    wm_cycle.active = true;
}


/**
 * @brief One step of the walk, raising and focusing what it lands on.
 *
 * @param forward Whether to step towards the back of the stack or the front.
 */
static void wm_cycle_step(bool forward) {

    const uint32_t focused = wm.focused ? wm.focused->id : 0;

    if (!wm_cycle.active || wm_cycle.index >= wm_cycle.count || wm_cycle.ids[wm_cycle.index] != focused) {
        wm_cycle_begin();
    }


    const size_t step = !wm.focused ? 0 : (forward ? 1 : wm_cycle.count - 1);

    for (size_t i = 0; i < wm_cycle.count; i++) {

        wm_cycle.index = (wm_cycle.index + step) % wm_cycle.count;

        wm_window_t* win = wm_window_from_id(wm_cycle.ids[wm_cycle.index]);

        if (!win || win->minimized) {
            continue;
        }

        wm_window_raise(win);
        wm_window_focus(win);

        return;
    }
}


/**
 * @brief Moves the focused window one step towards a side: a window snapped to the other half floats again, any other snaps.
 *
 * @param side -1 for the left, 1 for the right.
 */
static void wm_snap_step(int side) {

    wm_window_t* win = wm.focused;

    if (!win || !wm_window_listed(win)) {
        return;
    }

    wm_window_snap(win, win->snapped == -side ? 0 : side);
}


/**
 * @brief The windows Super+D hid, bottom of the stack first, until it shows them again.
 */
static struct {

    size_t count;
    uint32_t ids[WM_CYCLE_MAX];

} wm_desktop;


/**
 * @brief Minimises every window that is showing, or brings back the ones it hid last time when none is showing.
 */
static void wm_desktop_toggle(void) {

    wm_window_t* shown[WM_CYCLE_MAX];
    size_t count = 0;

    for (wm_window_t* win = wm.windows; win && count < WM_CYCLE_MAX; win = win->next) {

        if (!win->minimized && wm_window_listed(win)) {
            shown[count++] = win;
        }
    }

    if (count > 0) {

        wm_desktop.count = count;

        for (size_t i = 0; i < count; i++) {

            wm_desktop.ids[count - 1 - i] = shown[i]->id;

            wm_window_minimize(shown[i]);
        }

        return;
    }

    for (size_t i = 0; i < wm_desktop.count; i++) {

        wm_window_t* win = wm_window_from_id(wm_desktop.ids[i]);

        if (win && win->minimized) {
            wm_window_restore(win);
        }
    }

    wm_desktop.count = 0;
}


/**
 * @brief Acts on a key event, before the focused client sees it.
 *
 * @param vkey The key code.
 * @param down Whether the key went down or came up.
 * @return true when the key was a binding and must not reach the client.
 */
bool wm_keys_handle(uint16_t vkey, uint8_t down) {

    const uint16_t modifier = wm_modifier_of(vkey);

    if (modifier) {

        if (down) {

            wm.keyboard.super_tap = modifier == WM_MOD_SUPER && wm.keyboard.modifiers == 0;

            wm.keyboard.modifiers |= modifier;

        } else {

            wm.keyboard.modifiers &= (uint16_t)~modifier;

            if (modifier == WM_MOD_ALT || modifier == WM_MOD_SUPER) {
                wm_cycle.active = false;
            }

            if (modifier == WM_MOD_SUPER && wm.keyboard.super_tap) {
                wm_taskbar_drawer_toggle();
            }

            wm.keyboard.super_tap = false;
        }

        return false;
    }


    if (vkey >= KEY_CNT) {
        return false;
    }


    const size_t word  = vkey / 32;
    const uint32_t bit = 1U << (vkey % 32);

    if (down) {
        wm.keyboard.super_tap = false;
    }

    if (!down) {

        if (!(wm_swallowed[word] & bit)) {
            return false;
        }

        wm_swallowed[word] &= ~bit;
        return true;
    }

    if (!wm_session_active()) {
        return false;
    }

    if (wm_taskbar_menu_key(vkey)) {
        wm_swallowed[word] |= bit;
        return true;
    }

    if (wm_swallowed[word] & bit) {
        return true;
    }

    if (vkey == KEY_ESC && wm_taskbar_dismiss()) {
        wm_swallowed[word] |= bit;
        return true;
    }


    for (size_t i = 0; i < WM_ARRAY_COUNT(wm_bindings); i++) {

        if (wm_bindings[i].vkey != vkey) {
            continue;
        }

        if (wm_bindings[i].modifiers != wm.keyboard.modifiers) {
            continue;
        }


        wm_swallowed[word] |= bit;

        switch (wm_bindings[i].action) {

            case WM_ACTION_SPAWN:
                wm_spawn(wm_bindings[i].argv);
                break;

            case WM_ACTION_CLOSE:
                wm_window_request_close(wm.focused);
                break;

            case WM_ACTION_KILL:
                wm_client_kill(wm.focused ? wm.focused->client : NULL);
                break;

            case WM_ACTION_CYCLE_NEXT:
                wm_cycle_step(true);
                break;

            case WM_ACTION_CYCLE_PREV:
                wm_cycle_step(false);
                break;

            case WM_ACTION_MAXIMIZE:
                wm_window_toggle_maximize(wm.focused);
                break;

            case WM_ACTION_RESTORE_OR_MINIMIZE:

                if (wm.focused && wm_window_tiled(wm.focused)) {
                    wm_window_snap(wm.focused, 0);
                } else {
                    wm_window_minimize(wm.focused);
                }

                break;

            case WM_ACTION_SNAP_LEFT:
            case WM_ACTION_SNAP_RIGHT:
                wm_snap_step(wm_bindings[i].action == WM_ACTION_SNAP_LEFT ? -1 : 1);
                break;

            case WM_ACTION_SHOW_DESKTOP:
                wm_desktop_toggle();
                break;

            case WM_ACTION_ACTIVATE:
                wm_taskbar_activate(wm_bindings[i].index);
                break;

            case WM_ACTION_SESSION:
                wm_taskbar_session_toggle();
                break;

            case WM_ACTION_SCREENSHOT:
                wm_screenshot_take(&wm.display, NULL, 0);
                break;

        }

        return true;
    }

    return false;
}


/**
 * @brief Reaps the zombies left by spawned clients, which nothing else waits for.
 */
static volatile sig_atomic_t wm_keys_exited = 1;


void wm_keys_on_child(int signum) {

    (void)signum;

    wm_keys_exited = 1;
}


void wm_keys_reap(void) {

    if (!wm_keys_exited) {
        return;
    }

    wm_keys_exited = 0;

    pid_t pid;

    while ((pid = waitpid(-1, NULL, WNOHANG)) > 0) {
        wm_session_reaped(pid);
    }
}
