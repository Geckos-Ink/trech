"""Read-only text viewer for model files opened from the model browser.

Model files are usually registered checkpoints whose SHA-256 the store verifies, so Studio shows
them read-only: nothing here can change their bytes. A single-line JSON file (how trainers write
weights) is shown indented for reading; the status line says so. Very large files show their
first ``MAX_BYTES`` only, with **Open with system app** for the rest.
"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Callable, Optional

from PySide6.QtCore import QUrl
from PySide6.QtGui import QDesktopServices, QFont, QTextDocument
from PySide6.QtWidgets import (
    QDialog, QHBoxLayout, QLabel, QLineEdit, QPlainTextEdit, QPushButton, QVBoxLayout,
)

from .code_editor import _JsHighlighter

MAX_BYTES = 8 * 1024 * 1024


def readable_text(path: Path, max_bytes: int = MAX_BYTES) -> tuple[str, str]:
    """The text to show for ``path`` and a one-line note about how it was prepared."""
    path = Path(path)
    size = path.stat().st_size
    with path.open("rb") as handle:
        raw = handle.read(max_bytes)
    text = raw.decode("utf-8", errors="replace")
    if size > max_bytes:
        return text, f"first {max_bytes // (1024 * 1024)} MB of {size / (1024 * 1024):.1f} MB shown; read-only"
    if path.suffix == ".json" and "\n" not in text.strip():
        try:
            return json.dumps(json.loads(text), indent=2), "single-line JSON shown indented; the file is unchanged; read-only"
        except ValueError:
            pass
    return text, "read-only"


class FileViewer(QDialog):
    """Non-modal, reused for every file the browser opens."""

    def __init__(self, parent=None, open_external: Optional[Callable[[Path], bool]] = None) -> None:
        super().__init__(parent)
        self.setWindowTitle("Model file")
        self.resize(900, 700)
        self._open_external = open_external or (lambda p: QDesktopServices.openUrl(QUrl.fromLocalFile(str(p))))
        self.path: Optional[Path] = None
        self.path_label = QLabel()
        self.path_label.setWordWrap(True)
        self.note = QLabel()
        self.note.setProperty("role", "muted")
        self.find_box = QLineEdit()
        self.find_box.setPlaceholderText("Find (Enter for next)")
        self.find_box.returnPressed.connect(lambda: self.find(self.find_box.text()))
        self.external_button = QPushButton("Open with system app")
        self.external_button.clicked.connect(lambda: self.path is not None and self._open_external(self.path))
        self.text = QPlainTextEdit()
        self.text.setReadOnly(True)
        self.text.setLineWrapMode(QPlainTextEdit.NoWrap)
        font = QFont("Menlo, Consolas, monospace")
        font.setStyleHint(QFont.Monospace)
        self.text.setFont(font)
        self._highlighter = _JsHighlighter(self.text.document())
        bar = QHBoxLayout()
        bar.addWidget(self.find_box, 1)
        bar.addWidget(self.external_button)
        layout = QVBoxLayout(self)
        layout.addWidget(self.path_label)
        layout.addLayout(bar)
        layout.addWidget(self.text, 1)
        layout.addWidget(self.note)

    def show_file(self, path: Path) -> bool:
        path = Path(path)
        try:
            content, note = readable_text(path)
        except OSError as error:
            self.note.setText(f"cannot read {path}: {error}")
            return False
        self.path = path
        self.setWindowTitle(f"{path.name} — model file")
        self.path_label.setText(str(path))
        self.text.setPlainText(content)
        self.note.setText(note)
        self.show()
        self.raise_()
        return True

    def find(self, needle: str) -> bool:
        """Select the next match, wrapping to the top once."""
        if not needle:
            return False
        if self.text.find(needle):
            return True
        cursor = self.text.textCursor()
        cursor.movePosition(cursor.MoveOperation.Start)
        self.text.setTextCursor(cursor)
        return self.text.find(needle, QTextDocument.FindFlag(0))
