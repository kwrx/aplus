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

#include <crypt.h>
#include <errno.h>
#include <pwd.h>
#include <shadow.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <aplus/input.h>
#include <aplus/ui-control.h>
#include <aplus/ui-widgets.h>
#include <aplus/ui.h>
#include <aplus/ulog.h>


#define GREETER_MARGIN       24
#define GREETER_COLUMN       280
#define GREETER_SPAN         468
#define GREETER_CLOCK        104
#define GREETER_CLOCK_SIZE   88.0
#define GREETER_DATE_TOP     104
#define GREETER_DATE         24
#define GREETER_DATE_SIZE    16.0
#define GREETER_AVATAR_TOP   180
#define GREETER_AVATAR       96
#define GREETER_AVATAR_SIZE  40.0
#define GREETER_NAME_TOP     292
#define GREETER_NAME         28
#define GREETER_NAME_SIZE    20.0
#define GREETER_ENTRY_TOP    340
#define GREETER_CONTROL      40
#define GREETER_LOGIN_TOP    388
#define GREETER_ERROR_TOP    440
#define GREETER_ERROR        28
#define GREETER_ERROR_SIZE   13.0
#define GREETER_SWITCH       36
#define GREETER_SWITCH_SPAN  90
#define GREETER_POWER        36
#define GREETER_POWER_ICON   24
#define GREETER_POWER_SIZE   14.0
#define GREETER_SHUTDOWN_W   128
#define GREETER_RESTART_W    112
#define GREETER_HOST         20
#define GREETER_HOST_SIZE    13.0
#define GREETER_HOST_WIDTH   320
#define GREETER_GAP          8
#define GREETER_SCRIM        0.45
#define GREETER_SIZE         8192
#define GREETER_USERS_MAX    32
#define GREETER_UID_MIN      1000
#define GREETER_NOBODY       65534
#define GREETER_SHUTDOWN     "/usr/sbin/shutdown"


typedef struct {

    char name[UI_CTL_USER_MAX];
    char initial[8];

} greeter_user_t;


static struct {

    ui_connection_t* conn;
    ui_window_t* window;
    ui_view_t* view;

    ui_theme_t theme;

    ui_widget_t* clock;
    ui_widget_t* date;
    ui_widget_t* avatar;
    ui_widget_t* initial;
    ui_widget_t* previous;
    ui_widget_t* next;
    ui_widget_t* name;
    ui_widget_t* password;
    ui_widget_t* login;
    ui_widget_t* pill;
    ui_widget_t* error;
    ui_widget_t* poweroff;
    ui_widget_t* restart;
    ui_widget_t* host;

    greeter_user_t list[GREETER_USERS_MAX];
    size_t count;
    size_t selected;

    char hostname[64];
    time_t shown;

    bool done;

} greeter;


static bool greeter_shell_allowed(const char* shell) {

    if (!shell || shell[0] == '\0') {
        return true;
    }

    bool allowed = false;

    setusershell();

    for (const char* s = getusershell(); s; s = getusershell()) {

        if (strcmp(s, shell) == 0) {
            allowed = true;
            break;
        }
    }

    endusershell();

    return allowed;
}


static bool greeter_locked(const char* name) {

    struct spwd* sp = getspnam(name);

    if (!sp || !sp->sp_pwdp) {
        return true;
    }

    return sp->sp_pwdp[0] == '!' || sp->sp_pwdp[0] == '*';
}


static void greeter_initial(const char* name, char* out, size_t size) {

    const unsigned char c = (unsigned char)name[0];

    if (c >= 'a' && c <= 'z') {
        snprintf(out, size, "%c", c - 'a' + 'A');
        return;
    }

    size_t length = 1;

    while (name[length] && ((unsigned char)name[length] & 0xC0) == 0x80) {
        length++;
    }

    snprintf(out, size, "%.*s", (int)length, name);
}


static void greeter_load_users(void) {

    greeter.count = 0;

    setpwent();

    for (struct passwd* pw = getpwent(); pw && greeter.count < GREETER_USERS_MAX; pw = getpwent()) {

        if (pw->pw_uid < GREETER_UID_MIN || pw->pw_uid == GREETER_NOBODY || !pw->pw_name[0]) {
            continue;
        }

        if (strlen(pw->pw_name) >= UI_CTL_USER_MAX || !greeter_shell_allowed(pw->pw_shell) || greeter_locked(pw->pw_name)) {
            continue;
        }

        greeter_user_t* user = &greeter.list[greeter.count++];

        snprintf(user->name, sizeof(user->name), "%s", pw->pw_name);
        greeter_initial(pw->pw_name, user->initial, sizeof(user->initial));
    }

    endpwent();
}


static bool greeter_equal(const char* a, const char* b) {

    const size_t la = strlen(a);
    const size_t lb = strlen(b);

    unsigned char diff = la != lb;

    for (size_t i = 0; i < la && i < lb; i++) {
        diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
    }

    return diff == 0;
}


static bool greeter_check(const char* name, const char* password) {

    struct spwd* sp = getspnam(name);

    if (!sp || !sp->sp_pwdp) {
        return false;
    }

    const char* hash = sp->sp_pwdp;

    if (hash[0] == '\0') {
        return password[0] == '\0';
    }

    if (hash[0] == '!' || hash[0] == '*') {
        return false;
    }

    const char* computed = crypt(password, hash);

    return computed && greeter_equal(computed, hash);
}


static ui_color_t greeter_alpha(ui_color_t color, double alpha) {

    color.a = alpha;

    return color;
}


static void greeter_set_error(const char* text) {

    const bool shown = text != NULL;

    ui_label_set_text(greeter.error, text ? text : "");

    ui_widget_set_visible(greeter.pill, shown);
    ui_widget_set_visible(greeter.error, shown);
}


static void greeter_show_clock(void) {

    const time_t now = time(NULL);

    struct tm tm;

    if (!localtime_r(&now, &tm)) {
        return;
    }

    char clock[16];
    char date[64];

    strftime(clock, sizeof(clock), "%H:%M", &tm);
    strftime(date, sizeof(date), "%A %d %B", &tm);

    ui_label_set_text(greeter.clock, clock);
    ui_label_set_text(greeter.date, date);

    greeter.shown = now - tm.tm_sec;
}


static int greeter_clock_timeout(void) {

    struct timespec ts;

    clock_gettime(CLOCK_REALTIME, &ts);

    struct tm tm;

    if (!localtime_r(&ts.tv_sec, &tm)) {
        return 1000;
    }

    return (60 - tm.tm_sec) * 1000 - (int)(ts.tv_nsec / 1000000) + 10;
}


static void greeter_show_user(void) {

    const bool any = greeter.count > 0;

    ui_label_set_text(greeter.initial, any ? greeter.list[greeter.selected].initial : "?");
    ui_label_set_text(greeter.name, any ? greeter.list[greeter.selected].name : "No accounts");

    ui_widget_set_visible(greeter.previous, greeter.count > 1);
    ui_widget_set_visible(greeter.next, greeter.count > 1);
}


static void greeter_select(size_t index) {

    if (greeter.count == 0) {
        return;
    }

    greeter.selected = index % greeter.count;

    ui_entry_clear(greeter.password);

    greeter_set_error(NULL);
    greeter_show_user();

    ui_view_focus(greeter.view, greeter.password);
}


static void greeter_on_previous(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    greeter_select(greeter.selected + greeter.count - 1);
}


static void greeter_on_next(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    greeter_select(greeter.selected + 1);
}


static void greeter_on_typing(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    if (ui_entry_text(greeter.password)[0]) {
        greeter_set_error(NULL);
    }
}


static void greeter_submit(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    if (greeter.count == 0) {
        return;
    }

    const greeter_user_t* selected = &greeter.list[greeter.selected];


    char password[256];

    snprintf(password, sizeof(password), "%s", ui_entry_text(greeter.password));

    ui_entry_clear(greeter.password);

    const bool ok = greeter_check(selected->name, password);

    explicit_bzero(password, sizeof(password));

    if (!ok) {

        ulog_warnf("failed login for %s", selected->name);

        sleep(1);

        greeter_set_error("Wrong password");
        ui_view_focus(greeter.view, greeter.password);
        return;
    }


    ui_msg_ctl_reply_t reply;

    memset(&reply, 0, sizeof(reply));

    if (ui_control_session_begin(selected->name, &reply) < 0) {

        ulog_errorf("cannot start the session of %s: %s", selected->name, reply.text[0] ? reply.text : strerror(errno));

        greeter_set_error(reply.text[0] ? reply.text : strerror(errno));
        return;
    }

    ulog_infof("logged in %s", selected->name);

    greeter.done = true;
}


static void greeter_power(const char* how) {

    pid_t pid = fork();

    if (pid < 0) {
        greeter_set_error(strerror(errno));
        return;
    }

    if (pid == 0) {
        execl(GREETER_SHUTDOWN, GREETER_SHUTDOWN, how, "now", (char*)NULL);
        _exit(127);
    }
}


static void greeter_on_restart(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    greeter_power("--reboot");
}


static void greeter_on_poweroff(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    greeter_power("--poweroff");
}


static bool greeter_on_key(ui_view_t* view, uint16_t vkey, bool down, void* user) {

    (void)view;
    (void)user;

    if (!down || greeter.count < 2) {
        return false;
    }

    if (vkey == KEY_UP || vkey == KEY_LEFT) {
        greeter_on_previous(NULL, NULL);
        return true;
    }

    if (vkey == KEY_DOWN || vkey == KEY_RIGHT) {
        greeter_on_next(NULL, NULL);
        return true;
    }

    return false;
}


static void greeter_layout(ui_view_t* view, int width, int height, void* user) {

    (void)view;
    (void)user;

    const int cx  = width / 2;
    const int col = cx - GREETER_COLUMN / 2;

    int top = height / 2 - 300;

    if (top + GREETER_SPAN > height - 2 * GREETER_MARGIN - GREETER_POWER) {
        top = height - 2 * GREETER_MARGIN - GREETER_POWER - GREETER_SPAN;
    }

    if (top < GREETER_MARGIN) {
        top = GREETER_MARGIN;
    }

    ui_widget_set_rect(greeter.clock, 0, top, width, GREETER_CLOCK);
    ui_widget_set_rect(greeter.date, 0, top + GREETER_DATE_TOP, width, GREETER_DATE);


    const int avatar = top + GREETER_AVATAR_TOP;
    const int arrows = avatar + (GREETER_AVATAR - GREETER_SWITCH) / 2;

    ui_widget_set_rect(greeter.avatar, cx - GREETER_AVATAR / 2, avatar, GREETER_AVATAR, GREETER_AVATAR);
    ui_widget_set_rect(greeter.initial, cx - GREETER_AVATAR / 2, avatar, GREETER_AVATAR, GREETER_AVATAR);
    ui_widget_set_rect(greeter.previous, cx - GREETER_SWITCH_SPAN - GREETER_SWITCH / 2, arrows, GREETER_SWITCH, GREETER_SWITCH);
    ui_widget_set_rect(greeter.next, cx + GREETER_SWITCH_SPAN - GREETER_SWITCH / 2, arrows, GREETER_SWITCH, GREETER_SWITCH);

    ui_widget_set_rect(greeter.name, col, top + GREETER_NAME_TOP, GREETER_COLUMN, GREETER_NAME);
    ui_widget_set_rect(greeter.password, col, top + GREETER_ENTRY_TOP, GREETER_COLUMN, GREETER_CONTROL);
    ui_widget_set_rect(greeter.login, col, top + GREETER_LOGIN_TOP, GREETER_COLUMN, GREETER_CONTROL);
    ui_widget_set_rect(greeter.pill, col, top + GREETER_ERROR_TOP, GREETER_COLUMN, GREETER_ERROR);
    ui_widget_set_rect(greeter.error, col, top + GREETER_ERROR_TOP, GREETER_COLUMN, GREETER_ERROR);


    const int bottom = height - GREETER_MARGIN;

    ui_widget_set_rect(greeter.poweroff, GREETER_MARGIN, bottom - GREETER_POWER, GREETER_SHUTDOWN_W, GREETER_POWER);
    ui_widget_set_rect(greeter.restart, GREETER_MARGIN + GREETER_SHUTDOWN_W + GREETER_GAP, bottom - GREETER_POWER, GREETER_RESTART_W, GREETER_POWER);
    ui_widget_set_rect(greeter.host, width - GREETER_MARGIN - GREETER_HOST_WIDTH, bottom - GREETER_POWER + (GREETER_POWER - GREETER_HOST) / 2, GREETER_HOST_WIDTH, GREETER_HOST);
}


static void greeter_theme_init(void) {

    const ui_theme_t* system = ui_theme_system();

    greeter.theme = *ui_theme_dark();

    greeter.theme.primary        = system->primary;
    greeter.theme.on_primary     = system->on_primary;
    greeter.theme.font_regular   = system->font_regular;
    greeter.theme.font_medium    = system->font_medium;
    greeter.theme.font_bold      = system->font_bold;
    greeter.theme.font_size      = system->font_size;
    greeter.theme.corner_radius  = system->corner_radius;

    greeter.theme.background     = greeter_alpha(greeter.theme.background, GREETER_SCRIM);
    greeter.theme.surface_sunken = ui_rgba(0x00, 0x00, 0x00, 0.30);
}


static void greeter_colors(void) {

    const ui_theme_t* t = &greeter.theme;

    ui_label_set_color(greeter.clock, greeter_alpha(t->text, 0.95));
    ui_label_set_color(greeter.date, greeter_alpha(t->text, 0.70));
    ui_label_set_color(greeter.initial, t->text);
    ui_label_set_color(greeter.name, t->text);
    ui_label_set_color(greeter.error, greeter_alpha(t->text, 0.95));
    ui_label_set_color(greeter.host, greeter_alpha(t->text, 0.45));

    ui_panel_set_color(greeter.avatar, greeter_alpha(t->text, 0.10));
    ui_panel_set_border(greeter.avatar, greeter_alpha(t->text, 0.12), 1.0);

    ui_panel_set_color(greeter.pill, greeter_alpha(t->danger, 0.22));
    ui_panel_set_border(greeter.pill, greeter_alpha(t->danger, 0.50), 1.0);
}


static void greeter_restyle(ui_view_t* view, void* user) {

    (void)view;
    (void)user;

    greeter_theme_init();
    greeter_colors();
}


static void greeter_power_button(ui_widget_t* button, const char* icon) {

    ui_button_set_style(button, UI_BUTTON_STYLE_FLAT);
    ui_button_set_icon(button, icon);
    ui_button_set_icon_size(button, GREETER_POWER_ICON);
    ui_button_set_font(button, UI_FONT_MEDIUM, GREETER_POWER_SIZE);
}


static void greeter_switch_button(ui_widget_t* button, const char* icon) {

    ui_button_set_style(button, UI_BUTTON_STYLE_FLAT);
    ui_button_set_icon(button, icon);
    ui_button_set_icon_size(button, GREETER_POWER_ICON);
}


static int greeter_build(void) {

    if (gethostname(greeter.hostname, sizeof(greeter.hostname)) < 0 || greeter.hostname[0] == '\0') {
        snprintf(greeter.hostname, sizeof(greeter.hostname), "aplus");
    }

    greeter.hostname[sizeof(greeter.hostname) - 1] = '\0';


    greeter.clock    = ui_label_create(greeter.view, "");
    greeter.date     = ui_label_create(greeter.view, "");
    greeter.avatar   = ui_panel_create(greeter.view);
    greeter.initial  = ui_label_create(greeter.view, "");
    greeter.previous = ui_button_create(greeter.view, NULL, greeter_on_previous, NULL);
    greeter.next     = ui_button_create(greeter.view, NULL, greeter_on_next, NULL);
    greeter.name     = ui_label_create(greeter.view, "");
    greeter.password = ui_entry_create(greeter.view, "Password");
    greeter.login    = ui_button_create(greeter.view, "Log in", greeter_submit, NULL);
    greeter.pill     = ui_panel_create(greeter.view);
    greeter.error    = ui_label_create(greeter.view, "");
    greeter.poweroff = ui_button_create(greeter.view, "Shut down", greeter_on_poweroff, NULL);
    greeter.restart  = ui_button_create(greeter.view, "Restart", greeter_on_restart, NULL);
    greeter.host     = ui_label_create(greeter.view, greeter.hostname);

    if (!greeter.clock || !greeter.date || !greeter.avatar || !greeter.initial || !greeter.previous || !greeter.next || !greeter.name || !greeter.password || !greeter.login || !greeter.pill || !greeter.error || !greeter.poweroff ||
        !greeter.restart || !greeter.host) {
        return -1;
    }

    ui_panel_set_radius(greeter.avatar, GREETER_AVATAR / 2.0);
    ui_panel_set_radius(greeter.pill, GREETER_ERROR / 2.0);

    ui_label_set_font(greeter.clock, UI_FONT_REGULAR, GREETER_CLOCK_SIZE);
    ui_label_set_font(greeter.date, UI_FONT_MEDIUM, GREETER_DATE_SIZE);
    ui_label_set_font(greeter.initial, UI_FONT_MEDIUM, GREETER_AVATAR_SIZE);
    ui_label_set_font(greeter.name, UI_FONT_MEDIUM, GREETER_NAME_SIZE);
    ui_label_set_font(greeter.error, UI_FONT_MEDIUM, GREETER_ERROR_SIZE);
    ui_label_set_font(greeter.host, UI_FONT_REGULAR, GREETER_HOST_SIZE);

    ui_label_set_align(greeter.clock, UI_ALIGN_CENTER);
    ui_label_set_align(greeter.date, UI_ALIGN_CENTER);
    ui_label_set_align(greeter.initial, UI_ALIGN_CENTER);
    ui_label_set_align(greeter.name, UI_ALIGN_CENTER);
    ui_label_set_align(greeter.error, UI_ALIGN_CENTER);
    ui_label_set_align(greeter.host, UI_ALIGN_RIGHT);

    ui_entry_set_secret(greeter.password, true);
    ui_entry_on_submit(greeter.password, greeter_submit, NULL);
    ui_entry_on_change(greeter.password, greeter_on_typing, NULL);

    ui_button_set_style(greeter.login, UI_BUTTON_STYLE_PRIMARY);

    greeter_switch_button(greeter.previous, "go-previous-symbolic");
    greeter_switch_button(greeter.next, "go-next-symbolic");
    greeter_power_button(greeter.poweroff, "system-shutdown-symbolic");
    greeter_power_button(greeter.restart, "system-reboot-symbolic");

    greeter_set_error(NULL);
    greeter_show_clock();
    greeter_show_user();

    if (greeter.count == 0) {
        greeter_set_error("No account can log in here");
        ui_widget_set_enabled(greeter.login, false);
        ui_widget_set_enabled(greeter.password, false);
        return 0;
    }

    ui_view_focus(greeter.view, greeter.password);

    return 0;
}


static int greeter_loop(void) {

    while (!greeter.done && !ui_view_closed(greeter.view)) {

        if (time(NULL) - greeter.shown >= 60) {
            greeter_show_clock();
        }

        if (ui_view_present(greeter.view) < 0) {
            return -1;
        }


        int timeout = ui_view_timeout(greeter.view);

        const int minute = greeter_clock_timeout();

        if (timeout < 0 || timeout > minute) {
            timeout = minute;
        }


        ui_event_t event;

        const int got = ui_next_event(greeter.conn, &event, timeout);

        if (got < 0) {
            return -1;
        }

        if (got > 0) {
            ui_view_dispatch(greeter.view, &event);
        }
    }

    return 0;
}


int main(int argc, char** argv) {

    (void)argc;
    (void)argv;

    setvbuf(stdout, NULL, _IONBF, 0);

    if (geteuid() != 0) {
        fprintf(stderr, "aplus-greeter: must run as root\n");
        return 1;
    }


    greeter_load_users();


    greeter.conn = ui_connect(NULL, 5000);

    if (!greeter.conn) {
        ulog_errorf("ui_connect() failed: %s", strerror(errno));
        return 1;
    }

    greeter.window = ui_window_create_ex(greeter.conn, GREETER_SIZE, GREETER_SIZE, "Log in", UI_WINDOW_BORDERLESS | UI_WINDOW_CENTERED | UI_WINDOW_TRANSLUCENT | UI_WINDOW_BLUR);

    if (!greeter.window) {
        ulog_errorf("ui_window_create_ex() failed: %s", strerror(errno));
        ui_disconnect(greeter.conn);
        return 1;
    }

    greeter_theme_init();
    ui_theme_set(&greeter.theme);

    greeter.view = ui_view_create(greeter.window);

    if (!greeter.view || greeter_build() < 0) {

        ulog_errorf("cannot build the window");

        if (greeter.view) {
            ui_view_destroy(greeter.view);
        }

        ui_window_destroy(greeter.window);
        ui_disconnect(greeter.conn);
        return 1;
    }

    ui_view_on_key(greeter.view, greeter_on_key, NULL);
    ui_view_on_layout(greeter.view, greeter_layout, NULL);
    ui_view_on_theme(greeter.view, greeter_restyle, NULL);

    greeter_colors();


    const int status = greeter_loop();

    if (status < 0) {
        ulog_errorf("the connection to the server failed: %s", strerror(errno));
    }

    ui_view_destroy(greeter.view);
    ui_window_destroy(greeter.window);
    ui_disconnect(greeter.conn);

    return status < 0 || !greeter.done ? 1 : 0;
}
