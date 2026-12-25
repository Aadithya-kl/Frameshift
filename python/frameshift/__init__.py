"""Control FrameShift from Python.

A Runtime starts one `frameshift serve` process, which holds the model and paces its
GPU work. This module only exchanges lines of JSON with it and needs nothing beyond
the standard library.
"""
from __future__ import annotations

import collections
import json
import os
import pathlib
import queue
import shutil
import subprocess
import threading
from collections.abc import Iterator
from typing import Self

__all__ = ["FrameShiftError", "Runtime"]


class FrameShiftError(RuntimeError):
    """The runtime could not start, stopped unexpectedly or refused a request."""


def _find_executable(given: str | os.PathLike[str] | None) -> str:
    path = given or os.environ.get("FRAMESHIFT_EXE") or shutil.which("frameshift")
    if not path or not pathlib.Path(path).is_file():
        raise FrameShiftError("frameshift.exe was not found: pass executable=, set FRAMESHIFT_EXE or add it to PATH")
    return str(path)


class Runtime:
    """One loaded model and its scheduler.

    model       .tinf model file
    process     executable name of the foreground application, such as "game.exe";
                None follows the focused window
    settings    any command line setting, with underscores for dashes: min_share=0.05

    Use it as a context manager, or call start() and stop().
    """

    def __init__(self, model: str | os.PathLike[str], *, target_fps: float = 60, policy: str = "hybrid", process: str | None = None,
                 executable: str | os.PathLike[str] | None = None, **settings: object) -> None:
        self._command = [_find_executable(executable), "serve", "--json", "true", "--model", os.fspath(model),
                         "--target-fps", str(target_fps), "--policy", policy]
        if process:
            self._command += ["--process", process]
        for name, value in settings.items():
            self._command += [f"--{name.replace('_', '-')}", str(value).lower() if isinstance(value, bool) else str(value)]
        self._process: subprocess.Popen[str] | None = None
        self._events: queue.Queue[dict] = queue.Queue()
        self._messages: collections.deque[str] = collections.deque(maxlen=20)
        self._metrics: dict = {}
        self._replying = False

    def start(self, timeout: float = 60) -> Self:
        """Load the model. Returns once prompts are accepted."""
        if self._process:
            raise FrameShiftError("already started")
        self._events = queue.Queue()
        self._messages.clear()
        self._metrics = {}
        self._replying = False
        self._process = subprocess.Popen(self._command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                         text=True, encoding="utf-8", errors="replace")
        messages = threading.Thread(target=self._read_messages, args=(self._process,), daemon=True)
        messages.start()
        threading.Thread(target=self._read_events, args=(self._process, self._events, messages), daemon=True).start()
        try:
            while self._next_event(timeout)["event"] != "ready":
                pass
        except BaseException:
            self.stop()
            raise
        return self

    def generate(self, prompt: str, timeout: float = 60) -> Iterator[str]:
        """Yield the reply piece by piece. `timeout` limits the wait for each piece."""
        if not self._process or not self._process.stdin:
            raise FrameShiftError("not started")
        if self._replying:
            raise FrameShiftError("the previous reply has not been read to its end")
        self._replying = True
        line = prompt.replace("\\", "\\\\").replace("\r\n", "\n").replace("\n", "\\n")
        try:
            self._process.stdin.write(line + "\n")
            self._process.stdin.flush()
        except OSError as error:
            raise self._failure() from error
        return self._reply(timeout)

    def metrics(self) -> dict:
        """Measurements since start(), as of the end of the last reply. Missing values are None."""
        return dict(self._metrics)

    def stop(self) -> None:
        """End the process. An unfinished reply is abandoned."""
        process, self._process = self._process, None
        if not process:
            return
        try:
            process.stdin.close()  # end of input asks it to leave
        except OSError:
            pass  # it already has
        try:
            process.wait(timeout=.5 if self._replying else 10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()

    def __enter__(self) -> Self:
        return self.start()

    def __exit__(self, *_: object) -> None:
        self.stop()

    def _reply(self, timeout: float) -> Iterator[str]:
        refused = None
        while True:
            event = self._next_event(timeout)
            if event["event"] == "text":
                yield event["text"]
            elif event["event"] == "error":
                refused = event["message"]
            elif event["event"] == "done":
                self._metrics = event["session"] or {}
                self._replying = False
                if refused:
                    raise FrameShiftError(refused)
                return

    def _next_event(self, timeout: float) -> dict:
        try:
            event = self._events.get(timeout=timeout)
        except queue.Empty:
            raise FrameShiftError(f"no answer within {timeout:g} s") from None
        if event["event"] in ("ended", "closed"):
            raise self._failure()
        return event

    def _failure(self) -> FrameShiftError:
        return FrameShiftError("frameshift stopped: " + (" / ".join(self._messages) or "no message"))

    @staticmethod
    def _read_events(process: subprocess.Popen[str], events: queue.Queue[dict], messages: threading.Thread) -> None:
        with process.stdout:
            for line in process.stdout:
                events.put(json.loads(line))
        messages.join(timeout=5)  # so that a failure can say why
        events.put({"event": "ended"})

    def _read_messages(self, process: subprocess.Popen[str]) -> None:
        with process.stderr:
            for line in process.stderr:
                if line.strip():
                    self._messages.append(line.strip())
