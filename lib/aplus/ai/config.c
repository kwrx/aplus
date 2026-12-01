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

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <aplus/ai.h>

#define AI_CONFIG_STAGING  AI_CONFIG_PATH ".new"
#define AI_CONFIG_LINE_MAX 512
#define AI_CONFIG_MODE     0644


static char* ai_config_trim(char* text) {

    while (isspace((unsigned char)*text)) {
        text++;
    }

    size_t length = strlen(text);

    while (length > 0 && isspace((unsigned char)text[length - 1])) {
        text[--length] = '\0';
    }

    return text;
}


static bool ai_config_valid(const char* value) {

    const size_t length = strnlen(value, AI_CONFIG_VALUE_MAX);

    if (length == AI_CONFIG_VALUE_MAX) {
        return false;
    }

    if (length > 0 && (isspace((unsigned char)value[0]) || isspace((unsigned char)value[length - 1]))) {
        return false;
    }

    for (size_t i = 0; i < length; i++) {

        if (iscntrl((unsigned char)value[i])) {
            return false;
        }
    }

    return true;
}


int ai_config_read(ai_config_t* config) {

    memset(config, 0, sizeof(*config));

    FILE* fp = fopen(AI_CONFIG_PATH, "r");

    if (!fp) {
        return -1;
    }

    char line[AI_CONFIG_LINE_MAX];

    while (fgets(line, sizeof(line), fp)) {

        if (!strchr(line, '\n') && !feof(fp)) {

            int c;

            while ((c = fgetc(fp)) != EOF && c != '\n') {
            }

            continue;
        }

        char* key = ai_config_trim(line);

        if (*key == '\0' || *key == '#') {
            continue;
        }

        char* equal = strchr(key, '=');

        if (!equal) {
            continue;
        }

        *equal = '\0';

        key = ai_config_trim(key);

        const char* value = ai_config_trim(equal + 1);

        if (strcmp(key, "model") == 0 && ai_config_valid(value)) {
            snprintf(config->model, sizeof(config->model), "%s", value);
        }
    }

    fclose(fp);

    return 0;
}


int ai_config_write(const ai_config_t* config) {

    if (!ai_config_valid(config->model)) {

        errno = EINVAL;
        return -1;
    }

    if (config->model[0] == '\0') {

        if (unlink(AI_CONFIG_PATH) < 0 && errno != ENOENT) {
            return -1;
        }

        return 0;
    }

    const int fd = open(AI_CONFIG_STAGING, O_WRONLY | O_CREAT | O_TRUNC, AI_CONFIG_MODE);

    if (fd < 0) {
        return -1;
    }

    FILE* fp = fdopen(fd, "w");

    if (!fp) {

        const int e = errno;

        close(fd);
        unlink(AI_CONFIG_STAGING);

        errno = e;
        return -1;
    }

    const bool written = fchmod(fd, AI_CONFIG_MODE) == 0 && fprintf(fp, "model=%s\n", config->model) > 0;

    if (fclose(fp) != 0 || !written || rename(AI_CONFIG_STAGING, AI_CONFIG_PATH) < 0) {

        const int e = errno;

        unlink(AI_CONFIG_STAGING);

        errno = e;
        return -1;
    }

    return 0;
}
