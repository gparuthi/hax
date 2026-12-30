#!/usr/bin/env python3
"""A running REPL's live-state file: there before the first prompt, current right after a switch
that the session file does not have yet, following the context, and gone when hax ends."""

from __future__ import annotations

import json
import time
from pathlib import Path
from typing import Any

import harness

SCRIPT = """
    text one
    usage in=40000 out=2000 cost=0.25
    end-turn
    text two
    usage in=90000 out=1000 cost=0.5
    end-turn
    """


def live_files(home: Path) -> list[Path]:
    return sorted((home / ".local/state/hax/live").glob("*.json"))


def wait_state(home: Path, description: str, **want: Any) -> dict[str, Any]:
    """The one live file's contents once they hold `want`; None means the key is absent."""
    deadline = time.monotonic() + 10
    state: dict[str, Any] = {}
    while time.monotonic() < deadline:
        files = live_files(home)
        if len(files) == 1:
            state = json.loads(files[0].read_text())
            if all(state.get(key) == value for key, value in want.items()):
                return state
        time.sleep(0.05)
    harness.expect(False, f"{description}: wanted {want}, have {state}")
    return state


def wait_gone(home: Path, description: str) -> None:
    deadline = time.monotonic() + 10
    while live_files(home) and time.monotonic() < deadline:
        time.sleep(0.05)
    harness.expect(not live_files(home), description)


def start(home: Path, workdir: Path, args: list[str] | None = None) -> harness.Terminal:
    term = harness.Terminal(
        SCRIPT,
        args=args,
        home=home,
        workdir=workdir,
        extra_env={"HAX_NO_SESSION": "0", "HAX_CONTEXT_LIMIT": "200000"},
    )
    term.wait_for("❯")
    return term


def submit(term: harness.Terminal, text: str) -> None:
    term.type(text)
    term.send("Enter")


def test_follows_the_session() -> None:
    home, workdir = harness.make_home()
    term = start(home, workdir)
    wait_state(
        home,
        "before the first prompt",
        provider="mock",
        model="mock-model",
        context_tokens=None,
        context_limit=200000,
        session_id=None,
    )
    submit(term, "hi")
    before = wait_state(home, "after a turn", context_tokens=42000, cost_usd=0.25)
    harness.expect(bool(before.get("session_id")), "a started session is named")

    submit(term, "/model other-model")
    wait_state(home, "right after /model", model="other-model", context_tokens=42000)
    logs = list((home / ".local/state/hax/sessions").glob("*/*.jsonl"))
    harness.expect(
        len(logs) == 1 and "other-model" not in logs[0].read_text(),
        "the session file learns of the switch only at the next prompt",
    )
    submit(term, "again")
    wait_state(
        home, "after the next turn", model="other-model", context_tokens=91000, cost_usd=0.75
    )

    submit(term, "/new")
    wait_state(
        home, "after /new", cost_usd=0, context_tokens=None, session_id=None, model="other-model"
    )
    term.send("C-d")
    term.wait_exit()
    wait_gone(home, "a clean exit removes the file")

    resumed = start(home, workdir, args=[f"--resume={before['session_id']}"])
    wait_state(
        home,
        "after a restart",
        session_id=before["session_id"],
        context_tokens=91000,
        cost_usd=0.75,
    )
    resumed.send("C-d")
    resumed.wait_exit()


def test_session_only_switch() -> None:
    home, workdir = harness.make_home()
    term = start(home, workdir)
    submit(term, "/switch-local mock local-model low")
    wait_state(home, "right after /switch-local", provider="mock", model="local-model")
    term.send("C-d")
    term.wait_exit()


def test_closed_terminal() -> None:
    home, workdir = harness.make_home()
    term = start(home, workdir)
    wait_state(home, "while running", model="mock-model")
    term.close()
    wait_gone(home, "a closed terminal removes the file")


if __name__ == "__main__":
    harness.main(globals())
