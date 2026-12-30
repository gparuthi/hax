/* SPDX-License-Identifier: MIT */
#include "live_state.h"

#include <dirent.h>
#include <errno.h>
#include <jansson.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "xalloc.h"
#include "system/fs.h"
#include "system/path.h"

#define LIVE_STATE_VERSION 1

/* A fixed buffer, so the signal handler needs no allocation; empty when no file is out. */
static char live_path[PATH_MAX];
static char *last_written;
static int swept;

static void set_string(json_t *object, const char *key, const char *value)
{
    if (value && *value)
        json_object_set_new(object, key, json_string(value));
}

/* The process a file is named for, or 0 for any other name. */
static pid_t file_pid(const char *name)
{
    char *end;
    errno = 0;
    long pid = strtol(name, &end, 10);
    if (errno != 0 || end == name || strcmp(end, ".json") != 0 || pid <= 0 || pid > INT_MAX)
        return 0;
    return (pid_t)pid;
}

/* A killed process leaves its file behind. */
static void sweep_dead(const char *dir_path)
{
    DIR *dir = opendir(dir_path);
    if (!dir)
        return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        pid_t pid = file_pid(entry->d_name);
        if (pid > 0 && kill(pid, 0) != 0 && errno == ESRCH)
            unlinkat(dirfd(dir), entry->d_name, 0);
    }
    closedir(dir);
}

static char *encode(const struct live_state *state)
{
    json_t *object = json_object();
    json_object_set_new(object, "version", json_integer(LIVE_STATE_VERSION));
    json_object_set_new(object, "pid", json_integer(getpid()));
    set_string(object, "session_id", state->session_id);
    set_string(object, "provider", state->provider);
    set_string(object, "model", state->model);
    if (state->model_label && state->model && strcmp(state->model_label, state->model) != 0)
        set_string(object, "model_label", state->model_label);
    set_string(object, "effort", state->effort);
    set_string(object, "preset", state->preset);
    if (state->context_tokens >= 0)
        json_object_set_new(object, "context_tokens", json_integer(state->context_tokens));
    if (state->context_limit > 0)
        json_object_set_new(object, "context_limit", json_integer(state->context_limit));
    if (state->estimate_usd >= 0)
        json_object_set_new(object, "estimate_usd", json_real(state->estimate_usd));
    if (state->cost_usd >= 0) {
        json_object_set_new(object, "cost_usd", json_real(state->cost_usd));
        if (state->cost_estimated)
            json_object_set_new(object, "cost_estimated", json_true());
    }
    char *json = json_dumps(object, JSON_COMPACT);
    json_decref(object);
    return json;
}

void live_state_publish(const struct live_state *state)
{
    char *json = encode(state);
    if (!json)
        return;
    if (last_written && strcmp(last_written, json) == 0) {
        free(json);
        return;
    }
    char *dir = xdg_hax_state_path("live");
    if (!dir) {
        free(json);
        return;
    }
    if (!swept) {
        sweep_dead(dir);
        swept = 1;
    }
    char *path = xasprintf("%s/%ld.json", dir, (long)getpid());
    free(dir);
    char *line = xasprintf("%s\n", json);
    if (strlen(path) < sizeof(live_path)) {
        /* Named before it exists, so a signal during the write still finds it. */
        memcpy(live_path, path, strlen(path) + 1);
        /* A stale file would be read as current, so a failed write takes the old one down. */
        if (fs_write_atomic(path, line, strlen(line), 0) != 0) {
            live_state_remove();
            free(json);
            json = NULL;
        }
        free(last_written);
        last_written = json;
        json = NULL;
    }
    free(json);
    free(line);
    free(path);
}

void live_state_remove(void)
{
    int saved_errno = errno;
    if (live_path[0])
        unlink(live_path);
    live_path[0] = '\0';
    errno = saved_errno;
}
