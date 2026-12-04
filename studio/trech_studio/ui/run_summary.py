"""Run summary panel: the honest run header, grouped and labelled.

A view over :func:`trech_studio.run_summary.build_run_summary` — determinism/seed/physics list,
Geant4's primary tallies, the analytic cross-check gaps, the learned-inference counters (including
how many predictions ran outside their trained domain) and the hook sideband. Glue only: this
module formats rows someone else derived, and every caution shown here comes from the report.
"""

from __future__ import annotations

from typing import Dict, List, Optional

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QFrame,
    QLabel,
    QLineEdit,
    QScrollArea,
    QToolButton,
    QVBoxLayout,
    QWidget,
)

from ..run_summary import RunSummary

# More histogram sections than this (one per scored volume and quantity) start collapsed, so the
# tables above them stay in view; a section the user opened or closed keeps that state.
COLLAPSE_HISTOGRAMS_ABOVE = 6


def is_histogram_section(title: str) -> bool:
    return "histogram" in title.lower()


class RunSummaryPanel(QScrollArea):
    """Scrollable, sectioned view of one run's provenance/scores.

    Each section has a header button that collapses or expands it, and the filter box above the
    sections matches its text (case-insensitive) against section titles and row content: a section
    whose title matches shows every row, a section with matching rows shows only those rows, and
    the rest are hidden. Collapse
    choices persist by section title while Studio runs, so reopening a run keeps them.
    """

    def __init__(self, parent: Optional[QWidget] = None) -> None:
        super().__init__(parent)
        self.setWidgetResizable(True)
        self._body = QWidget(self)
        self._layout = QVBoxLayout(self._body)
        self._layout.setContentsMargins(12, 10, 12, 12)
        self._layout.setSpacing(6)
        self.setWidget(self._body)
        self._summary: Optional[RunSummary] = None
        self._sections: Dict[str, tuple] = {}     # title -> (container, header, body)
        # title -> [(searchable text, widgets of that row)] for the row-content filter
        self._rows: Dict[str, List[tuple]] = {}
        self._chosen: Dict[str, bool] = {}        # title -> collapsed, set by the user
        self.filter_edit: Optional[QLineEdit] = None
        self.show_message("No run loaded yet.")

    # --- public API ---------------------------------------------------------------------

    def summary(self) -> Optional[RunSummary]:
        """The report currently displayed (headless tests assert on this)."""
        return self._summary

    def section_titles(self) -> List[str]:
        return list(self._sections)

    def visible_section_titles(self) -> List[str]:
        """Titles the filter leaves listed (collapsed ones included)."""
        return [t for t, (box, _h, _b) in self._sections.items() if not box.isHidden()]

    def visible_rows(self, title: str) -> List[str]:
        """Searchable text of the rows the filter leaves listed in one section."""
        return [text for text, widgets in self._rows.get(title, []) if not widgets[0].isHidden()]

    def is_collapsed(self, title: str) -> bool:
        return self._sections[title][2].isHidden()

    def set_collapsed(self, title: str, collapsed: bool) -> None:
        """Collapse or expand one section, remembering the choice for later runs."""
        self._chosen[title] = collapsed
        self._apply_collapsed(title, collapsed)

    def set_filter(self, text: str) -> None:
        if self.filter_edit is not None:
            self.filter_edit.setText(text)

    def show_message(self, message: str) -> None:
        self._summary = None
        self._clear()
        label = QLabel(message, self._body)
        label.setWordWrap(True)
        label.setProperty("role", "warn")
        self._layout.addWidget(label)
        self._layout.addStretch(1)

    def show_summary(self, summary: RunSummary) -> None:
        previous_filter = self.filter_edit.text() if self.filter_edit is not None else ""
        self._summary = summary
        self._clear()
        if summary.is_empty:
            self.show_message(f"No provenance or scores in {summary.output_dir}.")
            return

        head = QLabel(f"<b>{summary.headline()}</b><br/>{summary.output_dir}", self._body)
        head.setWordWrap(True)
        head.setTextFormat(Qt.RichText)
        self._layout.addWidget(head)

        self.filter_edit = QLineEdit(self._body)
        self.filter_edit.setObjectName("run_summary_filter")
        self.filter_edit.setPlaceholderText("Filter by section title or row content (e.g. a volume name)…")
        self.filter_edit.setClearButtonEnabled(True)
        self.filter_edit.textChanged.connect(self._apply_filter)
        self._layout.addWidget(self.filter_edit)

        histograms = sum(is_histogram_section(s.title) for s in summary.sections)
        fold_histograms = histograms > COLLAPSE_HISTOGRAMS_ABOVE
        for section in summary.sections:
            title_text, n = section.title, 2
            while title_text in self._sections:  # keep titles unique for the lookup
                title_text, n = f"{section.title} ({n})", n + 1
            box = QWidget(self._body)
            box_layout = QVBoxLayout(box)
            box_layout.setContentsMargins(0, 0, 0, 0)
            box_layout.setSpacing(6)
            box_layout.addWidget(self._rule(box))
            header = QToolButton(box)
            header.setText(title_text)
            header.setToolButtonStyle(Qt.ToolButtonTextBesideIcon)
            header.setAutoRaise(True)
            header.setStyleSheet("font-weight: bold;")
            header.setToolTip("Collapse or expand this section")
            header.clicked.connect(lambda _checked=False, t=title_text: self.set_collapsed(t, not self.is_collapsed(t)))
            box_layout.addWidget(header)
            body = QWidget(box)
            body_layout = QVBoxLayout(body)
            body_layout.setContentsMargins(0, 0, 0, 0)
            body_layout.setSpacing(6)
            if section.note:
                body_layout.addWidget(self._note(section.note, parent=body))
            row_index: List[tuple] = []
            for row in section.rows:
                text = f"{_escape(row.label)}: <b>{_escape(row.value)}</b>"
                widget = QLabel(text, body)
                widget.setTextFormat(Qt.RichText)
                widget.setWordWrap(True)
                widget.setTextInteractionFlags(Qt.TextSelectableByMouse)
                if row.warn:
                    widget.setProperty("role", "warn")
                body_layout.addWidget(widget)
                widgets = [widget]
                if row.note:
                    note = self._note(row.note, indent=True, parent=body)
                    body_layout.addWidget(note)
                    widgets.append(note)
                row_index.append((f"{row.label} {row.value} {row.note or ''}".lower(), widgets))
            box_layout.addWidget(body)
            self._layout.addWidget(box)
            self._sections[title_text] = (box, header, body)
            self._rows[title_text] = row_index
            default = fold_histograms and is_histogram_section(title_text)
            self._apply_collapsed(title_text, self._chosen.get(title_text, default))

        for caveat in summary.caveats:
            self._layout.addWidget(self._note(caveat))
        self._layout.addStretch(1)
        if previous_filter:
            self.filter_edit.setText(previous_filter)

    # --- internals ----------------------------------------------------------------------

    def _apply_collapsed(self, title: str, collapsed: bool) -> None:
        _box, header, body = self._sections[title]
        body.setHidden(collapsed)
        header.setArrowType(Qt.RightArrow if collapsed else Qt.DownArrow)

    def _apply_filter(self, text: str) -> None:
        needle = text.strip().lower()
        for title, (box, _header, _body) in self._sections.items():
            rows = self._rows.get(title, [])
            whole = not needle or needle in title.lower()
            matched = 0
            for haystack, widgets in rows:
                show = whole or needle in haystack
                matched += show
                for widget in widgets:
                    widget.setHidden(not show)
            box.setHidden(not whole and matched == 0)

    def _clear(self) -> None:
        self._sections = {}
        self._rows = {}
        self.filter_edit = None
        while self._layout.count():
            item = self._layout.takeAt(0)
            widget = item.widget()
            if widget is not None:
                widget.deleteLater()

    def _note(self, text: str, indent: bool = False, parent: Optional[QWidget] = None) -> QLabel:
        label = QLabel(("    " if indent else "") + text, parent or self._body)
        label.setTextFormat(Qt.PlainText)
        label.setTextInteractionFlags(Qt.TextSelectableByMouse)
        label.setWordWrap(True)
        label.setProperty("role", "warn")
        return label

    def _rule(self, parent: Optional[QWidget] = None) -> QFrame:
        line = QFrame(parent or self._body)
        line.setFrameShape(QFrame.HLine)
        line.setFrameShadow(QFrame.Sunken)
        return line


def _escape(text: str) -> str:
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
