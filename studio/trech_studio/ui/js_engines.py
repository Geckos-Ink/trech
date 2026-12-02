"""Asynchronous ``trech engines`` probe for the JavaScript-engine selector.

Wrong: running ``trech engines`` on the GUI thread at start (up to 3 s of a frozen window, and a
rebuilt or swapped binary needed a Studio restart to show its engines). Right: a ``QProcess``
probe that reports through a signal, so Studio starts at once and the selector's refresh button
asks the binary again at any time. The report is parsed by ``engine.locator.parse_js_engines``,
the same reader as the blocking probe; nothing here changes what a run computes.
"""

from __future__ import annotations

from typing import Optional

from PySide6.QtCore import QObject, QProcess, QTimer, Signal

from ..engine.locator import EngineLocation, JsEngines, parse_js_engines


class JsEngineProbe(QObject):
    """Runs ``<engine> engines`` without blocking and emits ``finished(JsEngines)``.

    A new ``start`` while a probe runs abandons the old one (its result is never emitted), so the
    last request always wins. A probe that outlives ``timeout_ms`` is killed and reported as
    timed out. Only one ``QProcess`` exists at a time; it is connected to bound slots (no
    closures) and disconnected before it is killed or deleted, so no late signal reaches a
    probe that has moved on or been destroyed."""

    finished = Signal(object)

    def __init__(self, parent: Optional[QObject] = None, timeout_ms: int = 3000) -> None:
        super().__init__(parent)
        self._timeout_ms = timeout_ms
        self._process: Optional[QProcess] = None
        self._timer = QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.timeout.connect(self._on_timeout)

    def is_running(self) -> bool:
        return self._process is not None

    def start(self, engine: EngineLocation) -> None:
        self._release(kill=True)
        if not engine.available:
            self.finished.emit(JsEngines([], error=engine.describe()))
            return
        process = QProcess(self)
        process.finished.connect(self._on_finished)
        process.errorOccurred.connect(self._on_error)
        self._process = process
        self._timer.start(self._timeout_ms)
        process.start(str(engine.path), ["engines"])

    def stop(self) -> None:
        self._release(kill=True)

    def _release(self, kill: bool) -> Optional[QProcess]:
        """Detach the current process (signals disconnected), kill it if asked, and schedule its
        deletion; returns it so a finished probe can still read its output first."""
        process, self._process = self._process, None
        self._timer.stop()
        if process is None:
            return None
        process.finished.disconnect(self._on_finished)
        process.errorOccurred.disconnect(self._on_error)
        if kill and process.state() != QProcess.NotRunning:
            process.kill()
            process.waitForFinished(1000)
        process.deleteLater()
        return process

    def _on_finished(self, code: int, _status=None) -> None:
        process = self._process
        if process is None:
            return
        stdout = bytes(process.readAllStandardOutput()).decode("utf-8", "replace")
        stderr = bytes(process.readAllStandardError()).decode("utf-8", "replace")
        self._release(kill=False)
        self.finished.emit(parse_js_engines(code, stdout, stderr))

    def _on_error(self, error) -> None:
        process = self._process
        if process is None or error != QProcess.FailedToStart:
            return
        message = process.errorString()
        self._release(kill=False)
        self.finished.emit(JsEngines([], error=f"engines probe failed: {message}"))

    def _on_timeout(self) -> None:
        if self._process is None:
            return
        self._release(kill=True)
        self.finished.emit(JsEngines([], error=f"engines probe timed out after {self._timeout_ms / 1000:g} seconds"))
