/* SPDX-License-Identifier: MIT */
#ifndef HAX_LIVE_STATE_H
#define HAX_LIVE_STATE_H

/* What a running REPL is set to, for programs outside it: `<state>/hax/live/<pid>.json`. The
 * session file cannot serve, since it learns of a switch only at the next prompt and does not
 * exist before the first. The format is in docs/sessions.md. */

struct live_state {
    const char *session_id; /* NULL until the conversation has a session file */
    const char *provider;
    const char *model;
    const char *model_label;
    const char *effort; /* NULL when none is set */
    const char *preset;
    long context_tokens; /* negative when unknown */
    long context_limit;  /* 0 or less when unknown */
    double estimate_usd; /* token-based list price; negative when incomplete */
    double cost_usd;     /* the session's spend; negative when unknown */
    int cost_estimated;  /* some of it was priced from the model's rates */
};

/* Write this process's file when `state` differs from what it holds. Best-effort: failures are
 * silent. The first call also removes files left by processes that no longer exist. */
void live_state_publish(const struct live_state *state);

/* Remove this process's file. Async-signal-safe and idempotent. */
void live_state_remove(void);

#endif /* HAX_LIVE_STATE_H */
