/* SPDX-License-Identifier: MIT */
#include <jansson.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include "harness.h"
#include "live_state.h"
#include "xalloc.h"
#include "system/fs.h"

static char *state_home;

static char *live_file(long pid)
{
    return xasprintf("%s/hax/live/%ld.json", state_home, pid);
}

static json_t *read_own(void)
{
    char *path = live_file((long)getpid());
    json_t *object = json_load_file(path, 0, NULL);
    free(path);
    return object;
}

static void test_publishes_what_is_known(void)
{
    struct live_state state = {
        .session_id = "abc",
        .provider = "codex",
        .model = "gpt-6.2-sol",
        .model_label = "gpt-6.2-sol",
        .effort = "high",
        .preset = "",
        .context_tokens = 1200,
        .context_limit = 272000,
        .estimate_usd = 0.5,
        .cost_usd = 0.25,
        .cost_estimated = 1,
    };
    live_state_publish(&state);
    json_t *object = read_own();
    EXPECT(json_integer_value(json_object_get(object, "version")) == 1);
    EXPECT(json_integer_value(json_object_get(object, "pid")) == getpid());
    EXPECT_STR_EQ(json_string_value(json_object_get(object, "session_id")), "abc");
    EXPECT_STR_EQ(json_string_value(json_object_get(object, "provider")), "codex");
    EXPECT_STR_EQ(json_string_value(json_object_get(object, "model")), "gpt-6.2-sol");
    EXPECT_STR_EQ(json_string_value(json_object_get(object, "effort")), "high");
    EXPECT(json_integer_value(json_object_get(object, "context_tokens")) == 1200);
    EXPECT(json_integer_value(json_object_get(object, "context_limit")) == 272000);
    EXPECT(json_real_value(json_object_get(object, "estimate_usd")) == 0.5);
    EXPECT(json_real_value(json_object_get(object, "cost_usd")) == 0.25);
    EXPECT(json_is_true(json_object_get(object, "cost_estimated")));
    /* A label that repeats the id and an empty preset say nothing. */
    EXPECT(json_object_get(object, "model_label") == NULL);
    EXPECT(json_object_get(object, "preset") == NULL);
    json_decref(object);

    char *path = live_file((long)getpid());
    struct stat info;
    EXPECT(stat(path, &info) == 0 && (info.st_mode & 0777) == 0600);
    free(path);
}

static void test_unknown_values_are_absent(void)
{
    struct live_state state = {
        .provider = "mock", .context_tokens = -1, .cost_usd = -1, .estimate_usd = -1};
    live_state_publish(&state);
    json_t *object = read_own();
    EXPECT(json_object_size(object) == 3); /* version, pid, provider */
    json_decref(object);
}

static void test_unchanged_state_is_not_rewritten(void)
{
    struct live_state state = {.model = "one", .context_tokens = 5};
    live_state_publish(&state);
    char *path = live_file((long)getpid());
    EXPECT(unlink(path) == 0);
    live_state_publish(&state);
    EXPECT(access(path, F_OK) != 0);
    state.context_tokens = 6;
    live_state_publish(&state);
    EXPECT(access(path, F_OK) == 0);
    live_state_remove();
    EXPECT(access(path, F_OK) != 0);
    live_state_remove();
    free(path);
}

/* The first publish of a process sweeps, so the sweep is watched from a child. */
static void test_first_publish_sweeps_the_dead(void)
{
    pid_t dead = fork();
    if (dead == 0)
        _exit(0);
    EXPECT(waitpid(dead, NULL, 0) == dead);
    char *dead_path = live_file((long)dead);
    char *live_path = live_file((long)getpid());
    char *other_path = xasprintf("%s/hax/live/notes.json", state_home);
    EXPECT(fs_write_atomic(dead_path, "{}", 2, 0) == 0);
    EXPECT(fs_write_atomic(live_path, "{}", 2, 0) == 0);
    EXPECT(fs_write_atomic(other_path, "{}", 2, 0) == 0);
    pid_t child = fork();
    if (child == 0) {
        struct live_state state = {.model = "m", .context_tokens = -1};
        live_state_publish(&state);
        live_state_remove();
        _exit(0);
    }
    EXPECT(waitpid(child, NULL, 0) == child);
    EXPECT(access(dead_path, F_OK) != 0);
    EXPECT(access(live_path, F_OK) == 0);
    EXPECT(access(other_path, F_OK) == 0);
    unlink(live_path);
    free(dead_path);
    free(live_path);
    free(other_path);
}

int main(void)
{
    state_home = t_tempdir();
    setenv("XDG_STATE_HOME", state_home, 1);
    test_first_publish_sweeps_the_dead();
    test_publishes_what_is_known();
    test_unknown_values_are_absent();
    test_unchanged_state_is_not_rewritten();
    T_REPORT();
}
