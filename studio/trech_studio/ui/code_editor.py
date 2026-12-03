"""JS source drafts, syntax highlighting and local TRECH API completion.

The completion catalog describes executable bindings, not dynamic JS types or physics.
Run stays bound to the root scenario while included sources retain independent drafts.
"""

from __future__ import annotations

from pathlib import Path
import re
from typing import Optional, Tuple

from ..models import array_entry_text, in_models_array, models_array_spans
from PySide6.QtCore import QRegularExpression, QStringListModel, Qt, Signal
from PySide6.QtGui import (
    QColor,
    QFont,
    QSyntaxHighlighter,
    QTextCharFormat,
    QTextCursor,
    QTextFormat,
)
from PySide6.QtWidgets import (
    QHBoxLayout,
    QComboBox,
    QCompleter,
    QLabel,
    QPlainTextEdit,
    QTextEdit,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

_KEYWORDS = [
    "const", "let", "var", "function", "return", "if", "else", "for", "while",
    "new", "throw", "typeof", "true", "false", "null", "undefined", "this",
    "import", "export", "class", "extends", "of", "in", "break", "continue",
]

# TRECH scenario-surface identifiers worth highlighting so the authoring API stands out.
_TRECH_IDENTS = [
    "TRECH_INCLUDE", "TRECH_HELPERS", "TRECH_PUBCHEM", "TRECH_VALUE", "TRECH_CONFIG",
    "TRECH_HOOKS", "TRECH_STUDIO", "TRECH_FLOW", "TRECH_PARAMETERS", "TRECH_PARAMETER",
    "TRECH_VIEWS", "TRECH_VALIDATIONS", "TRECH_READ_JSON", "TRECH_ML", "TRECH_GEOMETRY",
    "ctx", "globalThis",
]

# Small, intentionally explicit catalog: keep in step with JsRuntime::dispatchHook,
# kTrechValueBootstrap and Config.cpp. Unknown/dynamic objects get no invented members.
_GLOBALS = tuple(name for name in _TRECH_IDENTS if name not in {"ctx", "globalThis"})
_MEMBERS = {
    # Library global installed by TRECH_INCLUDE("js/trech_ml.js") (model definitions/searches).
    "TRECH_ML": ("defineModel", "defineSearch", "modelEntry", "resolve", "candidates", "layerPlan",
                 "parameterCount", "describeStructure"),
    # Library global installed by TRECH_INCLUDE("js/trech_geometry.js") (procedural generators).
    "TRECH_GEOMETRY": ("volume", "sphereVolume", "grid", "ring", "layerStack", "concentricShells",
                       "audit", "assertClean"),
    "ctx": ("config", "runtime", "event", "step", "track", "state", "rng", "materials", "optics",
            "emit", "predict", "cascade", "evolve", "react", "interact", "operatorCatalog"),
    "ctx.rng": ("uniform", "int", "normal"),
    "ctx.runtime": ("seed", "nEvents", "mode", "runId"),
    "ctx.event": ("id", "edepMeV", "totalTrackLengthMm", "totalStepCount", "totalTrackCount",
                  "opticalPhotonSteps", "opticalPhotonTracks", "opticalPhotonTrackLengthMm"),
    "ctx.step": ("index", "edepMeV", "stepLengthMm", "trackId", "parentTrackId", "particle",
                 "volume", "process", "prePositionMm", "postPositionMm", "preTimeNs",
                 "postTimeNs", "preKineticEnergyMeV", "postKineticEnergyMeV"),
    "ctx.track": ("id", "parentId", "primary", "particle", "volume", "process", "positionMm",
                  "timeNs", "kineticEnergyMeV", "lengthMm", "stepCount"),
    "TRECH_VALUE": ("number", "integer", "boolean", "string", "choice"),
    "TRECH_HOOKS": ("onInit", "onRunStart", "onEventStart", "onTrackStart", "onStep",
                    "onTrackEnd", "onEventEnd", "onRunEnd"),
    "globalThis": _GLOBALS,
}
_CONFIG_MEMBERS = {
    "": ("environment", "medium", "detector", "beam", "beams", "run", "physics", "determinism", "system", "optics",
         "chemistry", "nuclear", "multiscale", "analytic", "precision", "materialProbe",
         "geometry", "materials", "models", "hooks", "stratify", "lab"),
    "detector": ("worldSizeMm", "worldMaterial", "mediumBoxMm", "mediumMaterial",
                 "temperatureK", "pressureAtm"),
    "run": ("nEvents", "seed", "threads", "timeBudgetSeconds", "precisionTarget"),
    "beam": ("name", "particle", "energyMeV", "direction", "originMm", "spotRadiusMm",
             "divergenceDeg", "energySpreadFractional", "polarization", "polarizationAngleDeg",
             "spectrum", "active"),
    "physics": ("list", "radioactiveDecayThresholdYears"),
    "determinism": ("mode",),
    "system": ("enable", "mode", "frame", "ensemble", "volumeMm3"),
    "optics": ("enable", "refractiveIndex", "absorptionLengthMm", "scatterLengthMm", "spectrum", "derive"),
    "chemistry": ("enable", "model", "solver"),
    "geometry": ("volumes", "overlapCheck", "refuseOn"),
    "models": ("name", "path", "scale", "operator_role", "element_kind", "required_context_keys"),
    "hooks": ("registered", "inputs", "maxStepCallbacks", "maxTrackCallbacks", "maxEmitsPerCallback",
              "maxEmitPayloadBytes"),
    "lab": ("enable", "mode", "commandSchema", "commandChannel", "targetHz", "roundsPerTick",
            "minRoundsPerTick", "maxRoundsPerTick", "roundLearningRate"),
}
_CONFIG_MEMBERS["beams"] = _CONFIG_MEMBERS["beam"]
# environment / medium / detector are aliases of one engine block (merged in that order).
_CONFIG_MEMBERS["environment"] = _CONFIG_MEMBERS["medium"] = _CONFIG_MEMBERS["detector"]
_JS_NON_CODE = re.compile(
    r'//[^\n]*|/\*[\s\S]*?(?:\*/|\Z)|'
    r'"(?:\\(?:[\s\S]|\Z)|[^"\\])*(?:"|\Z)|'
    r"'(?:\\(?:[\s\S]|\Z)|[^'\\])*(?:'|\Z)|"
    r'`(?:\\(?:[\s\S]|\Z)|[^`\\])*(?:`|\Z)'
)


def _code_mask(text: str) -> tuple[str, bool]:
    """Blank strings/comments while preserving offsets; suppress template literals too.

    This is a lexical helper, not a JS parser: aliases, computed keys and template
    interpolation are deliberately outside the completion surface.
    """
    parts, end, in_code = [], 0, True
    for match in _JS_NON_CODE.finditer(text):
        token = match.group()
        parts.append(text[end:match.start()])
        parts.append(re.sub(r"[^\n]+", lambda part: " " * len(part.group()), token))
        end = match.end()
        if end == len(text):
            if token.startswith("//"):
                in_code = False
            elif token.startswith("/*"):
                in_code = token.endswith("*/")
            else:
                # An escaped final quote belongs to the unfinished literal.
                slashes = len(token[:-1]) - len(token[:-1].rstrip("\\"))
                in_code = len(token) > 1 and token.endswith(token[0]) and slashes % 2 == 0
    parts.append(text[end:])
    return "".join(parts), in_code


_INDEX = re.compile(r"\[\d+\]")


def find_config_key(text: str, key: str) -> Optional[int]:
    """1-based line of the object member most likely behind an engine config path, or ``None``.

    The engine reports an ignored key as a config path (``beam.positionMm``,
    ``geometry.volumes[2].colour``), not a source position, so this is a lexical match: the
    path's last name written as an object key (``positionMm:``, ``"positionMm":``) outside
    comments. With several matches, the one with the nearest preceding parent name
    (``beam``) wins, then the first. A key built at run time (computed names, spreads,
    ``Object.assign``) is not found; the caller says so rather than guessing a line.
    """
    names = [n for n in _INDEX.sub("", key).split(".") if n]
    if not names:
        return None
    name, parent = names[-1], (names[-2] if len(names) > 1 else None)
    code, _ = _code_mask(text)
    starts: list[int] = []
    bare = re.compile(r"(?<![\w$.])" + re.escape(name) + r"\s*:")
    starts += [m.start() for m in bare.finditer(code)]
    # A quoted key is blanked in the mask; keep a source match only where a string literal
    # starts (a quoted name inside a comment is not a key).
    strings = {m.start() for m in _JS_NON_CODE.finditer(text) if m.group()[:1] in ("'", '"')}
    quoted = re.compile(r"([\"'])" + re.escape(name) + r"\1\s*:")
    starts += [m.start() for m in quoted.finditer(text) if m.start() in strings]
    if not starts:
        return None
    starts.sort()
    best = starts[0]
    if parent is not None:
        parent_key = re.compile(r"(?<![\w$.])[\"']?" + re.escape(parent) + r"[\"']?\s*[:=]")
        parents = [m.start() for m in parent_key.finditer(text)]
        scored = [(min((s - p for p in parents if p < s), default=None), s) for s in starts]
        near = [(d, s) for d, s in scored if d is not None]
        if near:
            best = min(near)[1]
    return text.count("\n", 0, best) + 1


def _config_key_members(code: str) -> tuple[str, ...]:
    """Recognize direct TRECH_CONFIG object keys, including nested arrays of objects."""
    # Frames hold delimiter, config path (None for unrelated JS), key-boundary offset.
    stack: list[tuple[str, Optional[str], int]] = []
    for match in re.finditer(r"[{}\[\](),]", code):
        char, index = match.group(), match.start()
        if char in "{[":
            path = None
            if char == "{" and re.search(r"\bTRECH_CONFIG\s*=\s*$", code[max(0, index - 128):index]):
                path = ""
            elif stack and stack[-1][1] is not None:
                parent_delimiter, parent_path, boundary = stack[-1]
                key = re.fullmatch(r"\s*([A-Za-z_$][\w$]*)\s*:\s*", code[boundary:index])
                if parent_delimiter == "{" and key:
                    path = ".".join(part for part in (parent_path, key.group(1)) if part)
                elif parent_delimiter == "[" and not code[boundary:index].strip():
                    path = parent_path
            stack.append((char, path, index + 1))
        elif char == "(":
            stack.append((char, None, index + 1))
        elif char in "}])":
            if stack:
                stack.pop()
        elif char == "," and stack:
            delimiter, path, _ = stack[-1]
            stack[-1] = (delimiter, path, index + 1)
    if stack:
        delimiter, path, boundary = stack[-1]
        if delimiter == "{" and path is not None and not code[boundary:].strip():
            return _CONFIG_MEMBERS.get(path, ())
    return ()


def completion_candidates(before_cursor: str) -> tuple[str, tuple[str, ...]]:
    """Return the current identifier prefix and its context-filtered candidates."""
    code, in_code = _code_mask(before_cursor)
    if not in_code:
        return "", ()
    # Known receiver paths are short. Bound regex backtracking independently of
    # document length, then retain the absolute prefix offset for config keys.
    offset = max(0, len(code) - 256)
    match = re.search(r"(?<![\w$.])((?:[A-Za-z_$][\w$]*\s*\.\s*)*)([A-Za-z_$][\w$]*)?$", code[offset:])
    if not match:
        return "", ()
    chain, prefix = match.group(1), match.group(2) or ""
    if chain:
        receiver = re.sub(r"\s+", "", chain)[:-1]
        receiver = receiver.removeprefix("globalThis.")
        members = _MEMBERS.get(receiver, ())
        for root in ("TRECH_CONFIG", "ctx.config"):
            if receiver == root or receiver.startswith(root + "."):
                members = _CONFIG_MEMBERS.get(receiver[len(root):].lstrip("."), ())
                break
    else:
        members = _config_key_members(code[:offset + match.start(2)] if match.group(2) else code)
        if not members and prefix:
            members = _GLOBALS
    return prefix, tuple(sorted(member for member in members if member.startswith(prefix)))


class _JsEditor(QPlainTextEdit):
    """Completion on a known receiver, or explicitly with Ctrl+Space."""

    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self.completer = QCompleter(self)
        self.completer.setWidget(self)
        self.completer.setCompletionMode(QCompleter.PopupCompletion)
        self.completer.setCaseSensitivity(Qt.CaseSensitive)
        self._completion_model = QStringListModel(self)
        self.completer.setModel(self._completion_model)
        self.completer.activated[str].connect(self._accept_completion)
        self.cursorPositionChanged.connect(self.completer.popup().hide)
        self.textChanged.connect(self.completer.popup().hide)
        self.setToolTip("TRECH API suggestions: Ctrl+Space; Enter/Tab accepts, Escape dismisses")

    def _before_cursor(self) -> str:
        # QTextCursor uses UTF-16 offsets; selecting text avoids treating those as
        # Python character indices when comments contain emoji or other astral text.
        cursor = self.textCursor()
        cursor.movePosition(QTextCursor.Start, QTextCursor.KeepAnchor)
        return cursor.selectedText().replace("\u2029", "\n")

    def show_completions(self, explicit: bool = False) -> None:
        if self.textCursor().hasSelection() or self.isReadOnly():
            self.completer.popup().hide()
            return
        before = self._before_cursor()
        prefix, candidates = completion_candidates(before)
        member_prefix = re.search(r"\.\s*[A-Za-z_$][\w$]*$", before[-256:])
        if not candidates or (not explicit and len(prefix) < 2 and not before.endswith(".") and not member_prefix):
            self.completer.popup().hide()
            return
        if not explicit and candidates == (prefix,):
            self.completer.popup().hide()
            return
        self._completion_model.setStringList(list(candidates))
        self.completer.setCompletionPrefix(prefix)
        self.completer.popup().setCurrentIndex(self.completer.completionModel().index(0, 0))
        rect = self.cursorRect()
        rect.setWidth(max(220, self.completer.popup().sizeHintForColumn(0) + 24))
        self.completer.complete(rect)

    def _accept_completion(self, completion: str) -> None:
        prefix, candidates = completion_candidates(self._before_cursor())
        if self.isReadOnly() or self.textCursor().hasSelection() or completion not in candidates:
            return
        cursor = self.textCursor()
        after = self.toPlainText()[len(self._before_cursor()):]
        suffix = re.match(r"[A-Za-z0-9_$]*", after).group()
        cursor.beginEditBlock()
        for _ in prefix:
            cursor.movePosition(QTextCursor.PreviousCharacter)
        for _ in prefix + suffix:
            cursor.movePosition(QTextCursor.NextCharacter, QTextCursor.KeepAnchor)
        cursor.insertText(completion)
        cursor.endEditBlock()
        self.setTextCursor(cursor)
        self.completer.popup().hide()

    def keyPressEvent(self, event) -> None:  # noqa: N802
        if self.completer.popup().isVisible() and event.key() in {
            Qt.Key_Enter, Qt.Key_Return, Qt.Key_Escape, Qt.Key_Tab, Qt.Key_Backtab,
        }:
            event.ignore()  # QCompleter owns navigation/acceptance while its popup is open.
            return
        explicit = event.key() == Qt.Key_Space and event.modifiers() == Qt.ControlModifier
        if explicit:
            self.show_completions(explicit=True)
            return
        super().keyPressEvent(event)
        if ((event.key() in {Qt.Key_Backspace, Qt.Key_Delete}
             or event.text() and re.fullmatch(r"[A-Za-z0-9_$.]", event.text()))
                and not event.modifiers() & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)):
            self.show_completions()
        else:
            self.completer.popup().hide()


class _JsHighlighter(QSyntaxHighlighter):
    def __init__(self, document) -> None:
        super().__init__(document)
        self._rules = []

        def fmt(color: str, bold: bool = False, italic: bool = False) -> QTextCharFormat:
            f = QTextCharFormat()
            f.setForeground(QColor(color))
            if bold:
                f.setFontWeight(QFont.Bold)
            f.setFontItalic(italic)
            return f

        kw_fmt = fmt("#5aa9e0", bold=True)
        for kw in _KEYWORDS:
            self._rules.append((QRegularExpression(rf"\b{kw}\b"), kw_fmt))

        trech_fmt = fmt("#c98af0", bold=True)
        for ident in _TRECH_IDENTS:
            self._rules.append((QRegularExpression(rf"\b{ident}\b"), trech_fmt))

        self._rules.append((QRegularExpression(r"\b[0-9]+\.?[0-9]*([eE][-+]?[0-9]+)?\b"), fmt("#e0b25a")))
        self._rules.append((QRegularExpression(r"\"[^\"]*\"|'[^']*'|`[^`]*`"), fmt("#7fd18b")))
        # Comments last so they win over tokens inside them.
        self._comment_fmt = fmt("#6b7078", italic=True)
        self._rules.append((QRegularExpression(r"//[^\n]*"), self._comment_fmt))

    def highlightBlock(self, text: str) -> None:  # noqa: N802 (Qt naming)
        for pattern, char_fmt in self._rules:
            it = pattern.globalMatch(text)
            while it.hasNext():
                match = it.next()
                self.setFormat(match.capturedStart(), match.capturedLength(), char_fmt)


class CodeEditor(QWidget):
    """Scenario editor + Run/Save controls."""

    run_requested = Signal()
    save_requested = Signal()

    def __init__(self, parent: Optional[QWidget] = None) -> None:
        super().__init__(parent)
        self._path: Optional[Path] = None
        self._scenario: Optional[Path] = None
        self._drafts: dict[Path, str] = {}
        self._originals: dict[Path, str] = {}

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)

        toolbar = QHBoxLayout()
        self._path_label = QLabel("no scenario open", self)
        self._path_label.setProperty("role", "warn")
        self.run_button = QPushButton("Run ▶", self)
        self.run_button.clicked.connect(self.run_requested.emit)
        self.save_button = QPushButton("Save + apply UI", self)
        self.save_button.clicked.connect(self.save_requested.emit)
        toolbar.addWidget(self._path_label, 1)
        toolbar.addWidget(self.save_button)
        toolbar.addWidget(self.run_button)
        layout.addLayout(toolbar)
        self.sources = QComboBox(self)
        self.sources.setToolTip("Scenario and included JavaScript modules; Run always runs the scenario")
        self.sources.currentIndexChanged.connect(self._select_source)
        layout.addWidget(self.sources)

        self.editor = _JsEditor(self)
        self.editor.setTabStopDistance(28)
        font = QFont("Menlo, Consolas, monospace")
        font.setStyleHint(QFont.Monospace)
        font.setPointSize(12)
        self.editor.setFont(font)
        self.editor.setLineWrapMode(QPlainTextEdit.NoWrap)
        self._highlighter = _JsHighlighter(self.editor.document())
        self.editor.textChanged.connect(self._update_dirty_indicator)
        self.editor.textChanged.connect(self._mark_unknown_keys)
        layout.addWidget(self.editor, 1)
        # Config keys the engine reported it never reads, located in the sources by name.
        self._unknown_keys: tuple[str, ...] = ()
        self.unknown_keys_label = QLabel(self)
        self.unknown_keys_label.setWordWrap(True)
        self.unknown_keys_label.setProperty("role", "warn")
        self.unknown_keys_label.setTextFormat(Qt.RichText)
        self.unknown_keys_label.linkActivated.connect(self._jump_to_key)
        self.unknown_keys_label.setVisible(False)
        layout.addWidget(self.unknown_keys_label)

    # --- document API -------------------------------------------------------------------

    def load_file(self, path: Path) -> None:
        path = Path(path).resolve()
        content = path.read_text(encoding="utf-8")
        self._scenario = path
        self._drafts = {path: content}
        self._originals = {path: content}
        self._show_source(path, content)
        self.set_sources((path,))

    def _show_source(self, path: Path, content: str) -> None:
        self._path = path
        self.editor.setPlainText(content)
        self._mark_unknown_keys()
        self._update_dirty_indicator()
        self._path_label.setToolTip(str(path))
        self._path_label.setProperty("role", "run")
        self._path_label.style().unpolish(self._path_label)
        self._path_label.style().polish(self._path_label)

    def set_sources(self, paths) -> None:
        self.sources.blockSignals(True)
        self.sources.clear()
        for path in dict.fromkeys(Path(p).resolve() for p in [self._scenario, *paths] if p is not None):
            self.sources.addItem(path.name, str(path))
            self.sources.setItemData(self.sources.count() - 1, str(path), Qt.ToolTipRole)
        index = self.sources.findData(str(self._path))
        self.sources.setCurrentIndex(max(0, index))
        self.sources.blockSignals(False)
        self._update_dirty_indicator()

    def dirty_paths(self) -> tuple[Path, ...]:
        """Changed root/include drafts, including the currently visible text."""
        return tuple(path for path, original in self._originals.items()
                     if (self.text() if path == self._path else self._drafts[path]) != original)

    def source_paths(self) -> tuple[Path, ...]:
        """Inventoried sources and retained drafts, including dormant includes."""
        return tuple(dict.fromkeys([
            *(Path(self.sources.itemData(i)) for i in range(self.sources.count())),
            *self._drafts,
        ]))

    def _update_dirty_indicator(self) -> None:
        dirty = set(self.dirty_paths())
        if self._path is not None:
            self._path_label.setText(self._path.name + (" *" if self._path in dirty else ""))
        for index in range(self.sources.count()):
            path = Path(self.sources.itemData(index))
            self.sources.setItemText(index, path.name + (" *" if path in dirty else ""))

    def _select_source(self, index: int) -> None:
        raw = self.sources.itemData(index)
        if raw is None:
            return
        path = Path(raw)
        if path == self._path:
            return
        if self._path is not None:
            self._drafts[self._path] = self.text()
        try:
            content = self._drafts[path] if path in self._drafts else path.read_text(encoding="utf-8")
        except (OSError, UnicodeError) as exc:
            self._path_label.setText(f"Could not open {path.name}: {exc}")
            self.sources.blockSignals(True)
            self.sources.setCurrentIndex(self.sources.findData(str(self._path)))
            self.sources.blockSignals(False)
            return
        self._originals.setdefault(path, content)
        self._show_source(path, content)

    def save(self) -> Optional[Path]:
        if self._path is None:
            return None
        self._drafts[self._path] = self.text()
        changed = {path: content for path, content in self._drafts.items()
                   if content != self._originals[path]}
        for path in changed:
            if path.read_text(encoding="utf-8") != self._originals[path]:
                raise OSError(f"{path} changed outside Studio; reopen it before saving")
        for path, content in changed.items():
            path.write_text(content, encoding="utf-8")
            self._originals[path] = content
        self._update_dirty_indicator()
        return self._scenario

    def insert_model_entry(self, entry: str, include_line: Optional[str] = None) -> Tuple[bool, str]:
        """Insert a ``TRECH_ML.modelEntry(...)`` where a scenario reads it: in a ``models: [...]``
        array. At the cursor when the cursor sits directly in one; otherwise at the end of the
        file's only ``models: [...]`` array; refused when the file has none or several and the
        cursor is in none. Commas are added as the array needs. Returns ``(inserted, message)``."""
        if self._path is None:
            return False, "no scenario source is open"
        text = self.text()
        position = self.editor.textCursor().position()
        if in_models_array(text, position):
            return self.insert_snippet(array_entry_text(text, position, entry), include_line), \
                "inserted at the cursor, in a models: [...] array"
        spans = models_array_spans(text)
        if len(spans) == 1:
            close = spans[0][1]
            line = text.count("\n", 0, close) + 1
            return self.insert_snippet(array_entry_text(text, close, entry), include_line, position=close), \
                f"the cursor was not in a models: [...] array; added to the end of the one on line {line}"
        reason = "has no models: [...] array" if not spans else f"has {len(spans)} models: [...] arrays"
        return False, f"not inserted: the cursor is not in a models: [...] array and the file {reason}; place the cursor in one"

    def insert_snippet(self, snippet: str, include_line: Optional[str] = None, position: Optional[int] = None) -> bool:
        """Insert ``snippet`` at the cursor (or at ``position``) of the visible source as one
        undoable edit. When given, ``include_line`` goes after the file's last top-of-file
        ``TRECH_INCLUDE`` (or first line) unless the file already contains it. Nothing is saved;
        the draft becomes dirty."""
        if self._path is None:
            return False
        cursor = self.editor.textCursor()
        if position is not None:
            cursor.setPosition(position)
        cursor.beginEditBlock()
        cursor.insertText(snippet)
        end = cursor.position()
        if include_line and include_line not in self.text():
            lines = self.text().split("\n")
            at = 0
            for number, line in enumerate(lines):
                stripped = line.strip()
                if stripped.startswith("TRECH_INCLUDE("):
                    at = number + 1
                elif stripped and not stripped.startswith("//") and at:
                    break
            offset = sum(len(line) + 1 for line in lines[:at])
            cursor.setPosition(offset)
            cursor.insertText(include_line + "\n")
            if offset <= end:
                end += len(include_line) + 1
        cursor.endEditBlock()
        cursor.setPosition(end)
        self.editor.setTextCursor(cursor)
        return True

    # --- ignored config keys ------------------------------------------------------------

    def set_unknown_keys(self, keys) -> None:
        """Mark where the config keys the engine ignored (``trech inspect`` ``config_unknown_keys``)
        are written: the line is highlighted in the visible source, and a list under the editor
        links each key to its file and line (or says it was not found by name)."""
        self._unknown_keys = tuple(str(k) for k in keys or ())
        self._mark_unknown_keys()

    def unknown_key_locations(self) -> list[tuple[str, Optional[Path], Optional[int]]]:
        """``(key, path, line)`` per ignored key: the visible source first, then the other
        sources (drafts included); ``(key, None, None)`` when no source writes it by name."""
        order = [p for p in (self._path, *self.source_paths()) if p is not None]
        out = []
        for key in self._unknown_keys:
            found: tuple[Optional[Path], Optional[int]] = (None, None)
            for path in dict.fromkeys(order):
                line = find_config_key(self._source_text(path), key)
                if line is not None:
                    found = (path, line)
                    break
            out.append((key, *found))
        return out

    def _source_text(self, path: Path) -> str:
        if path == self._path:
            return self.text()
        if path in self._drafts:
            return self._drafts[path]
        try:
            return path.read_text(encoding="utf-8")
        except (OSError, UnicodeError):
            return ""

    def _mark_unknown_keys(self) -> None:
        if not hasattr(self, "unknown_keys_label"):
            return
        locations = self.unknown_key_locations()
        selections = []
        for _key, path, line in locations:
            if path != self._path or line is None:
                continue
            block = self.editor.document().findBlockByNumber(line - 1)
            selection = QTextEdit.ExtraSelection()
            selection.format.setBackground(QColor(224, 180, 90, 60))
            selection.format.setProperty(QTextFormat.FullWidthSelection, True)
            selection.cursor = QTextCursor(block)
            selections.append(selection)
        self.editor.setExtraSelections(selections)
        if not locations:
            self.unknown_keys_label.setVisible(False)
            return
        parts = []
        for index, (key, path, line) in enumerate(locations):
            if line is None:
                parts.append(f"<code>{key}</code> (not written by name in these sources)")
            else:
                parts.append(f'<a href="{index}"><code>{key}</code></a> ({path.name}:{line})')
        self.unknown_keys_label.setText("Ignored by the engine: " + ", ".join(parts))
        self.unknown_keys_label.setToolTip("The engine never reads these config keys (a misspelling or a "
                                           "removed option). Lines are matched by key name.")
        self.unknown_keys_label.setVisible(True)

    def _jump_to_key(self, href: str) -> None:
        locations = self.unknown_key_locations()
        try:
            _key, path, line = locations[int(href)]
        except (ValueError, IndexError):
            return
        if path is None or line is None:
            return
        if path != self._path:
            index = self.sources.findData(str(path))
            if index < 0:
                return
            self.sources.setCurrentIndex(index)
        block = self.editor.document().findBlockByNumber(line - 1)
        self.editor.setTextCursor(QTextCursor(block))
        self.editor.centerCursor()
        self.editor.setFocus()

    def scenario_path(self) -> Optional[Path]:
        return self._scenario

    def current_path(self) -> Optional[Path]:
        return self._path

    def text(self) -> str:
        return self.editor.toPlainText()
