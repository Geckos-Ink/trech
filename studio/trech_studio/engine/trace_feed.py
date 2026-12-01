"""Read an engine trace (``trech_trace.jsonl``) while the run is still writing it.

The engine flushes one JSON object per line (schema ``trech_trace_v1``, see
``docs/engine/engine_trace.md``). :class:`TraceTail` returns only the complete lines added
since the last poll. It keeps a partial last line for the next poll, and it starts again from
the top if the file is truncated or replaced by a new run. Qt-free, so it is unit-testable.
"""

from __future__ import annotations

import json
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence

LEVELS: Sequence[str] = ("off", "summary", "info", "debug", "trace")
LEVEL_RANK: Dict[str, int] = {name: rank for rank, name in enumerate(LEVELS)}
TRACE_FILE = "trech_trace.jsonl"


def level_rank(name: str) -> int:
    return LEVEL_RANK.get(str(name).lower(), LEVEL_RANK["info"])


def trace_spec(level: str, categories: Sequence[str] = ()) -> str:
    """``--trace`` value: ``<level>[:<cat>,...]``."""
    level = str(level).lower()
    if level not in LEVEL_RANK:
        raise ValueError(f"unknown trace level {level!r}")
    cats = [c.strip() for c in categories if c and c.strip()]
    return level + (":" + ",".join(cats) if cats else "")


def trace_args(level: str, categories: Sequence[str], path: Path) -> List[str]:
    """CLI arguments that request a trace at ``level`` into ``path`` (none when off)."""
    if str(level).lower() == "off":
        return []
    return ["--trace", trace_spec(level, categories), "--trace-file", str(path)]


def parse_categories(text: str) -> List[str]:
    return [c.strip() for c in str(text or "").replace(";", ",").split(",") if c.strip()]


@dataclass
class TraceTail:
    """Incremental reader of one trace file."""

    path: Path
    offset: int = 0
    _partial: bytes = b""
    _identity: Optional[tuple] = None
    bad_lines: int = 0
    resets: int = 0

    def reset(self) -> None:
        self.offset = 0
        self._partial = b""
        self._identity = None

    def poll(self) -> List[Dict[str, Any]]:
        """New complete records since the last call (empty while the file does not exist)."""
        try:
            stat = os.stat(self.path)
        except OSError:
            return []
        identity = (stat.st_dev, stat.st_ino)
        if self._identity is not None and (identity != self._identity or stat.st_size < self.offset):
            self.reset()
            self.resets += 1
        self._identity = identity
        if stat.st_size <= self.offset:
            return []
        try:
            with open(self.path, "rb") as handle:
                handle.seek(self.offset)
                chunk = handle.read(stat.st_size - self.offset)
        except OSError:
            return []
        self.offset += len(chunk)
        data = self._partial + chunk
        *lines, self._partial = data.split(b"\n")
        records: List[Dict[str, Any]] = []
        for raw in lines:
            raw = raw.strip()
            if not raw:
                continue
            try:
                record = json.loads(raw.decode("utf-8", "replace"))
            except ValueError:
                self.bad_lines += 1
                continue
            if isinstance(record, dict):
                records.append(record)
        return records


@dataclass
class TraceFilter:
    """What the panel shows: records up to ``level``, in ``categories`` (empty = all),
    whose text contains ``search``. The summary record and warnings/errors always pass the
    level check, as they do in the engine."""

    level: str = "info"
    categories: List[str] = field(default_factory=list)
    search: str = ""

    def accepts(self, record: Dict[str, Any]) -> bool:
        cat = str(record.get("cat", ""))
        loud = record.get("severity") in ("warn", "error")
        if cat != "summary" and not loud:
            if level_rank(record.get("level", "info")) > level_rank(self.level):
                return False
            if self.categories and cat not in self.categories:
                return False
        if self.search:
            needle = self.search.lower()
            return needle in describe(record).lower() or needle in json.dumps(record.get("data", "")).lower()
        return True


def where(record: Dict[str, Any]) -> str:
    hook = record.get("hook")
    if not hook:
        return ""
    event = record.get("event")
    return f"{hook}#{event}" if event is not None else str(hook)


def describe(record: Dict[str, Any]) -> str:
    """One-line rendering, like the engine's ``--trace-stderr`` copy."""
    parts = [f"[{record.get('level', '?')}]"]
    if record.get("severity"):
        parts.append(str(record["severity"]))
    parts.append(str(record.get("cat", "")))
    loc = where(record)
    if loc:
        parts.append(loc)
    parts.append(str(record.get("msg", "")))
    return " ".join(parts)


def compact(data: Any, limit: int = 240) -> str:
    if data is None:
        return ""
    text = json.dumps(data, separators=(",", ":"), ensure_ascii=False)
    return text if len(text) <= limit else text[: limit - 1] + "…"


def summary_kind(record: Dict[str, Any]) -> str:
    """``"batch"`` for a per-batch attribution summary, ``"run"`` for the run summary, else ``""``."""
    if record.get("cat") != "summary":
        return ""
    return "batch" if record.get("msg") == "batch attribution summary" else "run"


HOOK_COLUMNS: Sequence[str] = ("Hook", "Invocations", "With engine", "Emits", "Without inference", "Backed")


def hook_attribution(summary: Optional[Dict[str, Any]]) -> List[Dict[str, Any]]:
    """Per-hook rows of an attribution summary, the hooks whose emits had no engine result first.

    ``backed`` is the share of the hook's emits that came from invocations with at least one
    engine-backed ``ctx.*`` call (``None`` when the hook emitted nothing)."""
    rows: List[Dict[str, Any]] = []
    for hook, tally in ((summary or {}).get("hooks") or {}).items():
        if not isinstance(tally, dict):
            continue
        emits = int(tally.get("emits", 0) or 0)
        bare = int(tally.get("emits_without_inference", 0) or 0)
        rows.append({
            "hook": str(hook),
            "invocations": int(tally.get("invocations", 0) or 0),
            "invocations_with_engine": int(tally.get("invocations_with_engine", 0) or 0),
            "emits": emits,
            "emits_without_inference": bare,
            "backed": (emits - bare) / emits if emits else None,
        })
    rows.sort(key=lambda r: (-r["emits_without_inference"], -r["emits"], r["hook"]))
    return rows


ROLE_COLUMNS: Sequence[str] = ("Role", "Calls", "Engine-backed", "Authored laws", "Detail")


def role_attribution(summary: Optional[Dict[str, Any]]) -> List[Dict[str, Any]]:
    """Per-role rows of an attribution summary's ``roles`` block: the work a scenario labelled
    ``validation``, ``reference``, ``teacher`` or ``forced``, which the engine keeps off the
    decision path and does not count in the hook rows.

    Each row names its busiest ``ctx.*`` calls and authored laws in ``detail`` (most used first),
    so a reader sees *what* the off-path work was, not only how much of it there was."""
    rows: List[Dict[str, Any]] = []
    for role, tally in ((summary or {}).get("roles") or {}).items():
        if not isinstance(tally, dict):
            continue
        totals = tally.get("totals") or {}
        calls: Dict[str, int] = {}
        for call, outcomes in (tally.get("calls") or {}).items():
            if isinstance(outcomes, dict):
                calls[str(call)] = sum(int(n or 0) for n in outcomes.values())
        authored = {str(law): int(n or 0) for law, n in (tally.get("authored") or {}).items()}
        parts = [f"{name} x{n}" for name, n in sorted(calls.items(), key=lambda kv: (-kv[1], kv[0]))]
        parts += [f"law {name} x{n}" for name, n in sorted(authored.items(), key=lambda kv: (-kv[1], kv[0]))]
        rows.append({
            "role": str(role),
            "calls": int(totals.get("calls", sum(calls.values())) or 0),
            "engine_backed": int(totals.get("engine_backed", 0) or 0),
            "authored_reports": int(totals.get("authored_reports", sum(authored.values())) or 0),
            "detail": ", ".join(parts),
        })
    rows.sort(key=lambda r: (-(r["calls"] + r["authored_reports"]), r["role"]))
    return rows
