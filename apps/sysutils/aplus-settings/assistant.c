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
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <aplus/ai.h>

#include "settings.h"


#define ASSISTANT_ASK        "/usr/bin/ask"
#define ASSISTANT_ASK_PREFIX "ask: "
#define ASSISTANT_MODELS_MAX 64
#define ASSISTANT_UNLISTED   ASSISTANT_MODELS_MAX
#define ASSISTANT_DEFAULT    "Default"
#define ASSISTANT_ELLIPSIS   "\xE2\x80\xA6"

#if defined(CONFIG_HAVE_AI)
    #define ASSISTANT_PROVIDER CONFIG_AI_PROVIDER_URL
    #define ASSISTANT_BUILTIN  CONFIG_AI_API_MODEL
#else
    #define ASSISTANT_PROVIDER ""
    #define ASSISTANT_BUILTIN  ""
#endif


typedef enum {

    ASSISTANT_PROVIDER_ROW = 0,
    ASSISTANT_MODEL_ROW,

    ASSISTANT_ROWS,

} assistant_row_t;


static const char* const assistant_keys[ASSISTANT_ROWS] = {
    "Provider",
    "Model",
};


static struct {

    settings_header_t header;
    settings_card_t card;

    ui_widget_t* status;
    ui_widget_t* heading;
    ui_widget_t* list;

    char models[ASSISTANT_MODELS_MAX][AI_CONFIG_VALUE_MAX];
    size_t count;

    char current[AI_CONFIG_VALUE_MAX];

    bool asking;
    bool filling;

    settings_job_t lister;
    settings_job_t job;

} assistant;


static void assistant_report(const char* text) {
    settings_fit(assistant.status, text);
}


static void assistant_read(void) {

    ai_config_t config;

    ai_config_read(&config);

    snprintf(assistant.current, sizeof(assistant.current), "%s", config.model);
}


static void assistant_show(void) {

    char text[SETTINGS_TEXT_MAX];

    if (assistant.current[0]) {
        snprintf(text, sizeof(text), "%.100s", assistant.current);
    } else if (ASSISTANT_BUILTIN[0]) {
        snprintf(text, sizeof(text), ASSISTANT_DEFAULT " \xC2\xB7 %.96s", ASSISTANT_BUILTIN);
    } else {
        snprintf(text, sizeof(text), ASSISTANT_DEFAULT);
    }

    settings_row_set(&assistant.card.rows[ASSISTANT_MODEL_ROW], text);
    settings_row_set(&assistant.card.rows[ASSISTANT_PROVIDER_ROW], ASSISTANT_PROVIDER[0] ? ASSISTANT_PROVIDER : "Not built in");
}


static void assistant_update_controls(void) {
    ui_widget_set_enabled(assistant.list, assistant.count > 0 && !settings_job_running(&assistant.job));
}


static void assistant_fill(void) {

    assistant.filling = true;

    ui_list_clear(assistant.list);

    int selected = ui_list_add(assistant.list, ASSISTANT_DEFAULT, ASSISTANT_BUILTIN, (void*)(intptr_t)-1);

    bool found = assistant.current[0] == '\0';

    for (size_t i = 0; i < assistant.count; i++) {

        const int index = ui_list_add(assistant.list, assistant.models[i], NULL, (void*)(intptr_t)i);

        if (index >= 0 && strcmp(assistant.models[i], assistant.current) == 0) {
            selected = index;
            found    = true;
        }
    }

    if (!found) {
        selected = ui_list_add(assistant.list, assistant.current, assistant.count > 0 ? "Not offered by the provider" : NULL, (void*)(intptr_t)ASSISTANT_UNLISTED);
    }

    ui_list_select(assistant.list, selected);

    if (selected >= 0) {
        ui_list_scroll_to(assistant.list, selected);
    }

    assistant.filling = false;
}


static void assistant_take(const char* output) {

    assistant.count = 0;

    for (const char* p = output; *p && assistant.count < ASSISTANT_MODELS_MAX;) {

        const char* end     = strchr(p, '\n');
        const size_t length = end ? (size_t)(end - p) : strlen(p);

        if (length > 0 && length < AI_CONFIG_VALUE_MAX) {

            char* name = assistant.models[assistant.count];

            memcpy(name, p, length);
            name[length] = '\0';

            if (name[length - 1] == '\r') {
                name[length - 1] = '\0';
            }

            if (name[0]) {
                assistant.count++;
            }
        }

        p += length;

        if (*p) {
            p++;
        }
    }
}


static void assistant_on_listed(int status, const char* output) {

    if (status == 0) {

        assistant_take(output);

        if (assistant.count == 0) {
            assistant_report("The provider offers no models.");
        } else if (assistant.asking) {
            assistant_report("");
        }

    } else {

        char line[SETTINGS_TEXT_MAX];
        char text[SETTINGS_TEXT_MAX];

        settings_last_line(output, line, sizeof(line));

        const char* reason = strncmp(line, ASSISTANT_ASK_PREFIX, strlen(ASSISTANT_ASK_PREFIX)) == 0 ? line + strlen(ASSISTANT_ASK_PREFIX) : line;

        snprintf(text, sizeof(text), "No models to choose from: %.96s", reason[0] ? reason : "unknown error");
        assistant_report(text);

        assistant.count = 0;
    }

    assistant.asking = false;

    assistant_fill();
    assistant_update_controls();
}


static void assistant_list(void) {

    char* argv[] = {ASSISTANT_ASK, "--list-models", NULL};

    if (settings_job_run(&assistant.lister, ASSISTANT_ASK, argv, assistant_on_listed) < 0) {

        char text[SETTINGS_TEXT_MAX];

        snprintf(text, sizeof(text), "Cannot run " ASSISTANT_ASK ": %s", strerror(errno));
        assistant_report(text);

        assistant.count = 0;
        return;
    }

    assistant.asking = assistant.count == 0;

    if (assistant.asking) {
        assistant_report("Asking the provider for its models" ASSISTANT_ELLIPSIS);
    }
}


static void assistant_on_done(int status, const char* output) {

    if (settings_elevated(assistant.status, status, output, "Cannot change the model")) {

        char text[SETTINGS_TEXT_MAX];

        assistant_read();
        assistant_show();

        if (assistant.current[0]) {
            snprintf(text, sizeof(text), "The launcher and ask now answer with %.64s.", assistant.current);
        } else {
            snprintf(text, sizeof(text), "The launcher and ask answer with the default model again.");
        }

        assistant_report(text);
    }

    assistant_fill();
    assistant_update_controls();
}


static void assistant_on_select(ui_widget_t* widget, int index, void* user) {

    (void)user;

    if (assistant.filling || index < 0 || settings_job_running(&assistant.job)) {
        return;
    }

    const intptr_t i = (intptr_t)ui_list_item_user(widget, index);

    if (i >= (intptr_t)assistant.count) {
        return;
    }

    const char* model = i < 0 ? "" : assistant.models[i];

    if (strcmp(model, assistant.current) == 0) {
        return;
    }

    char message[SETTINGS_TEXT_MAX];

    char* helper[] = {"--assistant-helper", "default", NULL, NULL};

    if (model[0]) {

        snprintf(message, sizeof(message), "Let the assistant answer with %.64s", model);

        helper[1] = "model";
        helper[2] = (char*)model;

    } else {

        snprintf(message, sizeof(message), "Let the assistant answer with its default model");
    }

    if (settings_elevate(&assistant.job, assistant.status, message, helper, assistant_on_done) < 0) {
        assistant_fill();
        return;
    }

    assistant_update_controls();
}


static int assistant_build(void) {

    if (settings_header_build(&assistant.header, "Assistant", "The model the launcher and ask answer with.") < 0) {
        return -1;
    }

    if (settings_card_build(&assistant.card, assistant_keys, ASSISTANT_ROWS, 0) < 0) {
        return -1;
    }

    assistant.status  = settings_own(ui_label_create(settings.view, ""));
    assistant.heading = settings_heading("Models");
    assistant.list    = settings_own(ui_list_create(settings.view));

    if (!assistant.status || !assistant.heading || !assistant.list) {
        return -1;
    }

    ui_list_on_select(assistant.list, assistant_on_select, NULL);

    return 0;
}


static void assistant_layout(ui_rect_t page) {

    const int control = settings_control_height();
    const int line    = settings_line_height();

    int y = settings_header_place(&assistant.header, page, 0);

    y += settings_card_place(&assistant.card, page.x, y, page.width);

    ui_widget_set_rect(assistant.status, page.x, y + SETTINGS_GAP, page.width, line);

    y += SETTINGS_GAP + line + SETTINGS_GAP;

    ui_widget_set_rect(assistant.heading, page.x, y, page.width, control);

    y += control + SETTINGS_GAP;

    const int bottom = page.y + page.height;

    ui_widget_set_rect(assistant.list, page.x, y, page.width, bottom - y > 0 ? bottom - y : 0);

    if (ui_list_selected(assistant.list) >= 0) {
        ui_list_scroll_to(assistant.list, ui_list_selected(assistant.list));
    }
}


static void assistant_restyle(void) {

    settings_header_restyle(&assistant.header);
    settings_card_restyle(&assistant.card);

    ui_label_set_color(assistant.status, ui_theme()->text_muted);

    assistant_update_controls();
}


static void assistant_enter(void) {

    assistant_read();
    assistant_show();

    if (!settings_job_running(&assistant.lister) && !settings_job_running(&assistant.job)) {
        assistant_list();
    }

    assistant_fill();
    assistant_update_controls();
}


static int assistant_tick(uint64_t now, bool visible) {

    (void)now;
    (void)visible;

    settings_job_t* const jobs[] = {&assistant.lister, &assistant.job};

    int wait = -1;

    for (size_t i = 0; i < sizeof(jobs) / sizeof(jobs[0]); i++) {

        if (!settings_job_running(jobs[i])) {
            continue;
        }

        const int next = settings_job_poll(jobs[i]);

        if (next >= 0 && (wait < 0 || next < wait)) {
            wait = next;
        }
    }

    return wait;
}


int assistant_helper(int argc, char** argv) {

    ai_config_t config;

    ai_config_read(&config);

    if (argc == 1 && strcmp(argv[0], "default") == 0) {

        config.model[0] = '\0';

    } else if (argc == 2 && strcmp(argv[0], "model") == 0 && argv[1][0]) {

        if ((size_t)snprintf(config.model, sizeof(config.model), "%s", argv[1]) >= sizeof(config.model)) {
            fprintf(stderr, "the model name is too long\n");
            return 1;
        }

    } else {

        fprintf(stderr, "unknown request\n");
        return 1;
    }

    if (ai_config_write(&config) < 0) {
        fprintf(stderr, "cannot save " AI_CONFIG_PATH ": %s\n", strerror(errno));
        return 1;
    }

    return 0;
}


const settings_page_t settings_assistant = {
    .name    = "assistant",
    .label   = "Assistant",
    .icon    = "system-ai",
    .build   = assistant_build,
    .layout  = assistant_layout,
    .restyle = assistant_restyle,
    .enter   = assistant_enter,
    .tick    = assistant_tick,
};
