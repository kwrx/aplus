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
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "settings.h"


#define SETTINGS_JOB_POLL_MS 100
#define SETTINGS_ELEVATE_MAX 16


bool settings_job_running(const settings_job_t* job) {
    return job->pid > 0;
}


static int settings_job_spawn(settings_job_t* job, const char* path, char* const argv[], settings_done_fn done) {

    int fds[2];

    if (settings_job_running(job)) {
        errno = EBUSY;
        return -1;
    }

    if (pipe(fds) < 0) {
        return -1;
    }

    const pid_t pid = fork();

    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }

    if (pid == 0) {

        const int null = open("/dev/null", O_RDONLY);

        if (null >= 0) {
            dup2(null, STDIN_FILENO);
        }

        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);

        for (int fd = 3; fd < 256; fd++) {
            close(fd);
        }

        execv(path, argv);
        _exit(127);
    }

    close(fds[1]);

    fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);

    job->pid       = pid;
    job->fd        = fds[0];
    job->length    = 0;
    job->done      = done;
    job->output[0] = '\0';

    return 0;
}


static void settings_job_drain(settings_job_t* job) {

    for (;;) {

        char chunk[512];

        const ssize_t n = read(job->fd, chunk, sizeof(chunk));

        if (n <= 0) {
            break;
        }

        for (ssize_t i = 0; i < n; i++) {

            if (job->length + 1 >= sizeof(job->output)) {
                memmove(job->output, job->output + sizeof(job->output) / 2, sizeof(job->output) / 2);
                job->length -= sizeof(job->output) / 2;
            }

            job->output[job->length++] = chunk[i];
        }

        job->output[job->length] = '\0';
    }
}


int settings_job_poll(settings_job_t* job) {

    if (!settings_job_running(job)) {
        return -1;
    }

    settings_job_drain(job);

    int status;

    const pid_t e = waitpid(job->pid, &status, WNOHANG);

    if (e == 0) {
        return SETTINGS_JOB_POLL_MS;
    }

    settings_job_drain(job);

    close(job->fd);

    const settings_done_fn done = job->done;

    job->pid = 0;
    job->fd  = -1;

    done(e < 0 ? 1 : WIFEXITED(status) ? WEXITSTATUS(status) : 1, job->output);

    return settings_job_running(job) ? 0 : -1;
}


void settings_last_line(const char* output, char* out, size_t size) {

    size_t end = strlen(output);

    while (end > 0 && isspace((unsigned char)output[end - 1])) {
        end--;
    }

    size_t start = end;

    while (start > 0 && output[start - 1] != '\n' && output[start - 1] != '\r') {
        start--;
    }

    snprintf(out, size, "%.*s", (int)(end - start), output + start);
}


int settings_elevate(settings_job_t* job, ui_widget_t* report, const char* message, char* const helper[], settings_done_fn done) {

    char* argv[SETTINGS_ELEVATE_MAX] = {SETTINGS_SU, "-m", (char*)message, "--", SETTINGS_SELF};

    size_t argc = 5;

    for (size_t i = 0; helper[i]; i++) {

        if (argc + 1 >= SETTINGS_ELEVATE_MAX) {
            errno = E2BIG;
            return -1;
        }

        argv[argc++] = helper[i];
    }

    argv[argc] = NULL;

    if (settings_job_spawn(job, SETTINGS_SU, argv, done) < 0) {

        char text[SETTINGS_TEXT_MAX];

        snprintf(text, sizeof(text), "Cannot run " SETTINGS_SU ": %s", strerror(errno));
        settings_fit(report, text);
        return -1;
    }

    return 0;
}


bool settings_elevated(ui_widget_t* report, int status, const char* output, const char* what) {

    if (status == 0) {
        return true;
    }

    char text[SETTINGS_TEXT_MAX];
    char line[SETTINGS_TEXT_MAX];

    settings_last_line(output, line, sizeof(line));

    if (status == SETTINGS_DISMISSED) {
        snprintf(text, sizeof(text), "Cancelled, nothing changed.");
    } else if (status == SETTINGS_REFUSED && !line[0]) {
        snprintf(text, sizeof(text), "Not authorised, nothing changed.");
    } else {
        snprintf(text, sizeof(text), "%s: %.96s", what, line[0] ? line : "unknown error");
    }

    settings_fit(report, text);

    return false;
}
