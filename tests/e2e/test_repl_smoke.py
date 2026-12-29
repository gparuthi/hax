#!/usr/bin/env python3
"""The REPL renders a submitted prompt, the response, and its stats line, then exits 0 on Ctrl-D at
an empty prompt, erasing the prompt row so the resume hint takes its place. The echo drops a
submission's trailing blank lines, and Ctrl+G round-trips the buffer through $EDITOR, keeping it
when the editor fails."""

import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import harness


def test_prompt_response_exit() -> None:
    term = harness.Terminal(
        """
        text Hello from mock
        end-turn
        """,
        extra_env={"HAX_NO_SESSION": "0"},
    )
    term.wait_for("❯")
    term.type("hi")
    term.send("Enter")
    term.expect_screen(
        """
        ▌ hax › mock · mock-model
        ▌ ctrl-d quit · try /help

        ▌ hi

        Hello from mock

        {*}s

        ❯
        """
    )
    term.send("C-d")
    harness.expect(term.wait_exit() == 0, "Ctrl-D on an empty prompt exits 0")
    term.expect_screen(
        """
        ▌ hax › mock · mock-model
        ▌ ctrl-d quit · try /help

        ▌ hi

        Hello from mock

        {*}s

        resume with: hax --resume={*}
        """
    )


def test_local_switch_keeps_new_session_default() -> None:
    home, workdir = harness.make_home()
    state_dir = home / ".local" / "state" / "hax"
    state_dir.mkdir(parents=True)
    state_file = state_dir / "state.json"
    state_file.write_text(json.dumps({"provider": "mock", "model": "base-model", "effort": "low"}))
    term = harness.Terminal("", home=home, workdir=workdir)
    term.wait_for("❯")
    term.type("/switch-local mock other-model low")
    term.send("Enter")
    term.wait_for("session selection: mock other-model")
    harness.expect(json.loads(state_file.read_text())["model"] == "base-model", "default unchanged")
    fresh = harness.Terminal("", home=home, workdir=workdir)
    fresh.wait_for("mock · base-model")
    term.type("/switch-local unknown other-model low")
    term.send("Enter")
    term.wait_for("unknown provider")
    harness.expect(
        json.loads(state_file.read_text())["model"] == "base-model",
        "failure leaves default unchanged",
    )


def test_switch_after_usage_limit_and_continue() -> None:
    class LimitHandler(BaseHTTPRequestHandler):
        def do_POST(self) -> None:
            self.rfile.read(int(self.headers.get("Content-Length", "0")))
            body = json.dumps(
                {
                    "error": {
                        "message": "The usage limit has been reached",
                        "code": "usage_limit_reached",
                    }
                }
            ).encode()
            self.send_response(429)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, format: str, *args: object) -> None:
            pass

    server = ThreadingHTTPServer(("127.0.0.1", 0), LimitHandler)
    worker = threading.Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        term = harness.Terminal(
            "text Continued on mock\nend-turn",
            extra_env={
                "HAX_PROVIDER": "openai-compatible",
                "HAX_OPENAI_BASE_URL": f"http://127.0.0.1:{server.server_port}/v1",
                "HAX_OPENAI_API_KEY": "test",
                "HAX_MODEL": "mock",
            },
        )
        term.wait_for("❯")
        term.type("Test request")
        term.send("Enter")
        term.wait_for("HTTP 429: The usage limit has been reached")
        term.wait_for("enter to retry")
        term.type("/switch-local mock mock-model low")
        term.send("Enter")
        term.wait_for("session selection: mock mock-model")
        term.wait_for("enter to retry")
        term.send("Enter")
        term.wait_for("Continued on mock")
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


def test_submit_echo_drops_blank_lines() -> None:
    term = harness.Terminal(
        """
        text Hello from mock
        end-turn
        """
    )
    term.wait_for("❯")
    term.type("hi")
    term.send("C-j", "C-j", "Enter")
    term.expect_screen(
        """
        ▌ hax › mock · mock-model
        ▌ ctrl-d quit · try /help

        ▌ hi

        Hello from mock

        {*}s

        ❯
        """
    )


# Appends to the buffer it is handed, except that it fails after clobbering one reading "keep".
FAKE_EDITOR = """#!/bin/sh
text=$(cat "$1")
if [ "$text" = keep ]; then
    printf 'clobbered\\n' > "$1"
    exit 1
fi
printf '%s edited\\n' "$text" > "$1"
"""


def test_editor_round_trip() -> None:
    editor = harness.scratch_dir() / "editor"
    editor.write_text(FAKE_EDITOR)
    editor.chmod(0o755)
    term = harness.Terminal("end-turn", extra_env={"VISUAL": str(editor), "EDITOR": str(editor)})
    term.wait_for("❯")
    term.type("draft")
    term.send("C-g")
    term.expect_screen(
        """
        ▌ hax › mock · mock-model
        ▌ ctrl-d quit · try /help

        ❯ draft edited
        """
    )
    term.send("C-u")
    term.type("keep")
    term.send("C-g")
    term.expect_screen(
        """
        ▌ hax › mock · mock-model
        ▌ ctrl-d quit · try /help

        ❯ keep
        """
    )


harness.main(globals())
