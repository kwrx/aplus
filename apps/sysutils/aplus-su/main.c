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
#include <fcntl.h>
#include <getopt.h>
#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <aplus/input.h>
#include <aplus/ui-keymap.h>
#include <aplus/ui-widgets.h>
#include <aplus/ui.h>
#include <aplus/ulog.h>


#define SU_WIDTH        460
#define SU_HEIGHT       118
#define SU_PADDING      16
#define SU_GAP          8
#define SU_ICON         32
#define SU_TITLE        20
#define SU_LINE         18
#define SU_CONTROL      32
#define SU_BUTTON_WIDTH 84
#define SU_ATTEMPTS     3
#define SU_PENDING      -1
#define SU_GRANTED      0
#define SU_DISMISSED    126
#define SU_REFUSED      127
#define SU_NAME_MAX     64
#define SU_PATH_MAX     256
#define SU_SAFE_PATH    "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
#define SU_COMMAND      "aplus-terminal"
#define SU_LOG          "/var/log/auth.log"


typedef struct {

    char name[SU_NAME_MAX];
    char home[SU_PATH_MAX];
    char shell[SU_PATH_MAX];

    uid_t uid;
    gid_t gid;

} su_account_t;


static struct {

    ui_connection_t* conn;
    ui_window_t* window;
    ui_view_t* view;

    ui_widget_t* icon;
    ui_widget_t* title;
    ui_widget_t* detail;
    ui_widget_t* password;
    ui_widget_t* cancel;
    ui_widget_t* confirm;

    ui_theme_t theme;

    char question[160];
    bool failed;

    su_account_t target;
    char caller[SU_NAME_MAX];
    char described[256];

    const char* message;

    uid_t ruid;

    int attempts;
    int result;

} su = {.result = SU_PENDING};


static const char* const su_kept[] = {"TERM", "COLORTERM", "LANG", "LC_ALL", "LC_CTYPE", "LC_MESSAGES", "TZ", UI_KEYMAP_ENV};


static void su_scrub_environ(void) {

    char* values[sizeof(su_kept) / sizeof(su_kept[0])];

    for (size_t i = 0; i < sizeof(su_kept) / sizeof(su_kept[0]); i++) {

        const char* value = getenv(su_kept[i]);

        values[i] = value && strlen(value) < SU_PATH_MAX ? strdup(value) : NULL;
    }

    clearenv();

    for (size_t i = 0; i < sizeof(su_kept) / sizeof(su_kept[0]); i++) {

        if (values[i]) {
            setenv(su_kept[i], values[i], 1);
            free(values[i]);
        }
    }

    setenv("PATH", SU_SAFE_PATH, 1);
}


static void su_privileged(bool on) {

    if (setresuid((uid_t)-1, on ? 0 : su.ruid, (uid_t)-1) < 0) {

        fprintf(stderr, "aplus-su: cannot switch the effective user: %s\n", strerror(errno));
        _exit(1);
    }
}


static int su_lookup(const char* name, su_account_t* account) {

    struct passwd* pw = getpwnam(name);

    if (!pw) {
        return -1;
    }

    if (strlen(pw->pw_name) >= sizeof(account->name)) {
        return -1;
    }

    snprintf(account->name, sizeof(account->name), "%s", pw->pw_name);
    snprintf(account->home, sizeof(account->home), "%s", pw->pw_dir && pw->pw_dir[0] ? pw->pw_dir : "/");
    snprintf(account->shell, sizeof(account->shell), "%s", pw->pw_shell && pw->pw_shell[0] ? pw->pw_shell : "/bin/sh");

    account->uid = pw->pw_uid;
    account->gid = pw->pw_gid;

    return 0;
}


static bool su_equal(const char* a, const char* b) {

    const size_t la = strlen(a);
    const size_t lb = strlen(b);

    unsigned char diff = la != lb;

    for (size_t i = 0; i < la && i < lb; i++) {
        diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
    }

    return diff == 0;
}


static bool su_check(const char* password) {

    su_privileged(true);

    bool ok = false;

    struct spwd* sp = getspnam(su.target.name);

    if (sp && sp->sp_pwdp) {

        const char* hash = sp->sp_pwdp;

        if (hash[0] == '\0') {

            ok = password[0] == '\0';

        } else if (hash[0] != '!' && hash[0] != '*') {

            const char* computed = crypt(password, hash);

            ok = computed && su_equal(computed, hash);
        }
    }

    su_privileged(false);

    return ok;
}


static void su_open_log(void) {

    const int fd = open(SU_LOG, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);

    if (fd < 0) {
        return;
    }

    close(fd);

    ulog_init(SU_LOG, ULOG_INFO);
}


static void su_colors(void) {

    ui_label_set_color(su.title, su.theme.text);
    ui_label_set_color(su.detail, su.failed ? su.theme.danger : su.theme.text_muted);
}


static void su_set_status(const char* text) {

    su.failed = text != NULL;

    ui_label_set_text(su.detail, text ? text : su.question);

    su_colors();
}


static void su_on_confirm(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    if (su.result != SU_PENDING) {
        return;
    }


    char password[256];

    snprintf(password, sizeof(password), "%s", ui_entry_text(su.password));

    ui_entry_clear(su.password);

    const bool ok = su_check(password);

    explicit_bzero(password, sizeof(password));

    if (ok) {

        ulog_infof("%s is running %s as %s", su.caller, su.described, su.target.name);

        su.result = SU_GRANTED;
        return;
    }


    ulog_warnf("%s failed to authenticate as %s", su.caller, su.target.name);

    sleep(1);

    if (++su.attempts >= SU_ATTEMPTS) {
        su.result = SU_REFUSED;
        return;
    }


    char text[96];

    snprintf(text, sizeof(text), "Wrong password, %d %s left", SU_ATTEMPTS - su.attempts, SU_ATTEMPTS - su.attempts == 1 ? "attempt" : "attempts");

    su_set_status(text);

    ui_view_focus(su.view, su.password);
}


static void su_on_cancel(ui_widget_t* widget, void* user) {

    (void)widget;
    (void)user;

    if (su.result == SU_PENDING) {
        su.result = SU_DISMISSED;
    }
}


static bool su_on_key(ui_view_t* view, uint16_t vkey, bool down, void* user) {

    (void)view;
    (void)user;

    if (down && vkey == KEY_ESC) {
        su_on_cancel(NULL, NULL);
        return true;
    }

    return false;
}


static void su_layout(ui_view_t* view, int width, int height, void* user) {

    (void)view;
    (void)user;

    const int x  = SU_PADDING;
    const int w  = width - 2 * SU_PADDING;
    const int tx = x + SU_ICON + SU_GAP + 4;
    const int tw = width - SU_PADDING - tx;

    const int head = SU_TITLE + SU_LINE;
    const int y    = SU_PADDING;

    ui_widget_set_rect(su.icon, x, y + (head - SU_ICON) / 2, SU_ICON, SU_ICON);
    ui_widget_set_rect(su.title, tx, y, tw, SU_TITLE);
    ui_widget_set_rect(su.detail, tx, y + SU_TITLE, tw, SU_LINE);


    const int row     = height - SU_PADDING - SU_CONTROL;
    const int buttons = 2 * SU_BUTTON_WIDTH + SU_GAP;

    ui_widget_set_rect(su.password, x, row, w - buttons - SU_GAP, SU_CONTROL);
    ui_widget_set_rect(su.cancel, x + w - buttons, row, SU_BUTTON_WIDTH, SU_CONTROL);
    ui_widget_set_rect(su.confirm, x + w - SU_BUTTON_WIDTH, row, SU_BUTTON_WIDTH, SU_CONTROL);
}


static void su_theme_init(void) {

    su.theme = *ui_theme_system();

    su.theme.background = ui_rgba(0x00, 0x00, 0x00, 0.0);
}


static void su_restyle(ui_view_t* view, void* user) {

    (void)view;
    (void)user;

    su_theme_init();
    su_colors();
}


static void su_describe(char* const* argv, char* out, size_t size) {

    size_t used = 0;

    out[0] = '\0';

    for (size_t i = 0; argv[i] && used + 1 < size; i++) {

        const int n = snprintf(out + used, size - used, "%s%s", i ? " " : "", argv[i]);

        if (n < 0) {
            break;
        }

        used += (size_t)n < size - used ? (size_t)n : size - used - 1;
    }
}


static int su_build(char* const* argv) {

    char placeholder[96];

    su_describe(argv, su.described, sizeof(su.described));

    char title[sizeof(su.described) + 8];

    snprintf(title, sizeof(title), "Run %s", su.described);
    snprintf(su.question, sizeof(su.question), "Allow %s to do this as %s?", su.caller, su.target.name);
    snprintf(placeholder, sizeof(placeholder), "Password for %s", su.target.name);

    su.icon     = ui_image_create(su.view, "dialog-password");
    su.title    = ui_label_create(su.view, su.message ? su.message : title);
    su.detail   = ui_label_create(su.view, su.question);
    su.password = ui_entry_create(su.view, placeholder);
    su.cancel   = ui_button_create(su.view, "Cancel", su_on_cancel, NULL);
    su.confirm  = ui_button_create(su.view, "Confirm", su_on_confirm, NULL);

    if (!su.icon || !su.title || !su.detail || !su.password || !su.cancel || !su.confirm) {
        return -1;
    }

    ui_image_set_size(su.icon, SU_ICON);

    ui_label_set_font(su.title, UI_FONT_BOLD, 0.0);

    ui_entry_set_secret(su.password, true);
    ui_entry_on_submit(su.password, su_on_confirm, NULL);

    ui_button_set_style(su.confirm, UI_BUTTON_STYLE_PRIMARY);

    ui_view_focus(su.view, su.password);

    return 0;
}


static int su_loop(void) {

    while (su.result == SU_PENDING) {

        if (ui_view_closed(su.view)) {
            su.result = SU_DISMISSED;
            break;
        }

        if (ui_view_present(su.view) < 0) {
            return -1;
        }


        ui_event_t event;

        const int got = ui_next_event(su.conn, &event, ui_view_timeout(su.view));

        if (got < 0) {
            return -1;
        }

        if (got > 0) {
            ui_view_dispatch(su.view, &event);
        }
    }

    return 0;
}


static int su_ask(char* const* argv) {

    su.conn = ui_connect(NULL, 5000);

    if (!su.conn) {
        fprintf(stderr, "aplus-su: cannot reach the display server: %s\n", strerror(errno));
        return 1;
    }

    su.window = ui_window_create_ex(su.conn, SU_WIDTH, SU_HEIGHT, "Authentication", UI_WINDOW_DRAWER | UI_WINDOW_TOP | UI_WINDOW_TRANSLUCENT);

    if (!su.window) {
        fprintf(stderr, "aplus-su: cannot open the window: %s\n", strerror(errno));
        ui_disconnect(su.conn);
        return 1;
    }

    su_theme_init();
    ui_theme_set(&su.theme);

    su.view = ui_view_create(su.window);

    if (!su.view || su_build(argv) < 0) {

        fprintf(stderr, "aplus-su: cannot build the window\n");

        if (su.view) {
            ui_view_destroy(su.view);
        }

        ui_window_destroy(su.window);
        ui_disconnect(su.conn);
        return 1;
    }

    ui_view_on_key(su.view, su_on_key, NULL);
    ui_view_on_layout(su.view, su_layout, NULL);
    ui_view_on_theme(su.view, su_restyle, NULL);

    su_colors();


    const int status = su_loop();

    if (status < 0) {
        fprintf(stderr, "aplus-su: the connection to the display server failed: %s\n", strerror(errno));
    }

    ui_view_destroy(su.view);
    ui_window_destroy(su.window);
    ui_disconnect(su.conn);

    if (status < 0) {
        return 1;
    }

    return su.result;
}


static void su_exec(char* const* argv) {

    su_privileged(true);

    if (initgroups(su.target.name, su.target.gid) < 0 || setresgid(su.target.gid, su.target.gid, su.target.gid) < 0 || setresuid(su.target.uid, su.target.uid, su.target.uid) < 0) {
        fprintf(stderr, "aplus-su: cannot become %s: %s\n", su.target.name, strerror(errno));
        _exit(1);
    }

    if (su.target.uid != 0 && (getuid() == 0 || geteuid() == 0)) {
        _exit(1);
    }

    setenv("HOME", su.target.home, 1);
    setenv("USER", su.target.name, 1);
    setenv("LOGNAME", su.target.name, 1);
    setenv("SHELL", su.target.shell, 1);
    setenv("PATH", SU_SAFE_PATH, 1);

    execvp(argv[0], argv);

    fprintf(stderr, "aplus-su: %s: %s\n", argv[0], strerror(errno));
    _exit(SU_REFUSED);
}


static void show_usage(int status) {

    printf("Use: aplus-su [options]... [--] [command [args]...]\n"
           "Run a command as another user, root by default, after asking for that user's password.\n\n"
           "   -u, --user USER             run as USER instead of root\n"
           "   -m, --message TEXT          say what the command does, in place of its command line\n"
           "   -h, --help                  show this help\n\n"
           "Without a command it opens " SU_COMMAND ". It exits with 126 when the dialog is dismissed\n"
           "and 127 when the password is refused; otherwise the command replaces it.\n");

    exit(status);
}


int main(int argc, char** argv) {

    setvbuf(stdout, NULL, _IONBF, 0);

    su.ruid = getuid();

    if (geteuid() != 0) {
        fprintf(stderr, "aplus-su: must be installed setuid root\n");
        return 1;
    }

    su_open_log();

    su_privileged(false);

    su_scrub_environ();


    static struct option long_options[] = {
        {"user",    required_argument, NULL, 'u'},
        {"message", required_argument, NULL, 'm'},
        {"help",    no_argument,       NULL, 'h'},
        {NULL,      0,                 NULL, 0  }
    };

    const char* user = "root";

    int c, idx;

    while ((c = getopt_long(argc, argv, "+u:m:h", long_options, &idx)) != -1) {

        switch (c) {

            case 'u':
                user = optarg;
                break;
            case 'm':
                su.message = optarg;
                break;
            case 'h':
                show_usage(0);
                break;
            default:
                show_usage(1);
                break;
        }
    }


    static char* fallback[] = {SU_COMMAND, NULL};

    char* const* command = optind < argc ? &argv[optind] : fallback;


    if (su_lookup(user, &su.target) < 0) {
        fprintf(stderr, "aplus-su: unknown user %s\n", user);
        return 1;
    }

    struct passwd* caller = getpwuid(su.ruid);

    if (caller && caller->pw_name) {
        snprintf(su.caller, sizeof(su.caller), "%s", caller->pw_name);
    } else {
        snprintf(su.caller, sizeof(su.caller), "uid %d", (int)su.ruid);
    }


    if (su.ruid != 0 && su.ruid != su.target.uid) {

        const int result = su_ask(command);

        if (result != SU_GRANTED) {
            return result;
        }
    }

    su_exec(command);

    return SU_REFUSED;
}
