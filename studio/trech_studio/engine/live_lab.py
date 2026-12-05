"""Studio's live scenario lab: personalise a running scenario without restarting Geant4.

``LiveScenarioLab`` keeps one ``trech lab <scenario.js>`` session (``engine/lab.py``) and
turns Studio edits into the engine's transactional re-evaluations:

* an Options-panel change (a typed ``TRECH_VALUE``) becomes one ``params`` command with only
  the values that changed, debounced so a dragged slider sends one command, then one batch;
* the session runs with ``--watch``, so saving a file the active script generation read (its
  entry, a ``TRECH_INCLUDE`` or a ``TRECH_READ_JSON`` file) just runs one batch: the engine
  re-evaluates the scenario first when, and only when, those files' bytes changed (an edit
  made outside Studio counts too, and a save without changes keeps the hook state);
* an Inspector edit of the lab's own output becomes one ``patch`` command (``patch()``): the
  changed config sections, layered over the scenario on every later re-evaluation;
* ``batch()`` runs one more batch on the current script, and ``set_continuous(True)`` keeps
  batches coming, one at a time, paced to the lab's ``targetHz``.

The engine decides what is accepted. A change that only touches the hook layer swaps in a new
script generation on the same Geant4 kernel. A change bound to the initialized kernel (beam,
geometry, physics, scoring, models, the set of hooks) cannot run on it: the engine says so
(``lab_patch`` with ``restart_required``, or ``lab_restart_required`` for a re-evaluation),
and this controller restarts the session with the same scenario, the parameter values last
asked for and every patch sent so far (``--patches``). That restart is the handshake: a fresh
kernel is built from the patched config, and the next batch runs on it.

Each finished batch reports its round-plan telemetry, the ``onRunEnd`` emits it wrote and, when
the session captures (``--viz``), the scene manifest it wrote, so the viewport can redraw.

This is a client of the engine's lab protocol, not a second engine: Studio never evaluates
the scenario or decides how anything is predicted.
"""

from __future__ import annotations

import json
from copy import deepcopy
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence

from PySide6.QtCore import QObject, QTimer, Signal

from .lab import LabSession
from .locator import EngineLocation

PATCHES_FILE = "studio_lab_patches.json"
VIZ_SCENE_FILE = "trech_viz_scene.json"
# Refusals of a re-evaluation leave the queued batch to run; others are a refused batch.
_REEVALUATION_REFUSALS = ("re-evaluation refused", "watched edit refused")


def _encode(value: Any) -> str:
    return json.dumps(value, separators=(",", ":"), sort_keys=True)


class LiveScenarioLab(QObject):
    """One scenario-backed ``trech lab`` session driven by Studio edits."""

    info = Signal(str)               # human-readable progress lines for the console
    error = Signal(str)              # refusals and failures
    generation_changed = Signal(dict)  # lab_script status after a start or accepted change
    batch_finished = Signal(dict)    # {"round_plan", "emits", "generation", "js_engine", "viz_scene"}
    status_changed = Signal(dict)    # status(): for the status widget
    restarted = Signal(int)          # restarts so far, after a kernel-bound change
    stopped = Signal(int)

    def __init__(self, engine: EngineLocation, parent: Optional[QObject] = None,
                 debounce_ms: int = 250, session: Optional[LabSession] = None) -> None:
        super().__init__(parent)
        self.session = session if session is not None else LabSession(engine, self)
        self.output_dir: Optional[Path] = None
        self.events: Optional[int] = None    # None: the engine's adaptive round count
        self._scenario: Optional[Path] = None
        self._extra_args: List[str] = []
        self._sent: Dict[str, str] = {}      # TRECH_VALUE id -> JSON the active request used
        self._pending: Dict[str, Any] = {}
        self._patches: List[Dict[str, Any]] = []
        self._emit_offset = 0
        self._restarts = 0
        self._restarting = False
        self._restart_pending: Optional[str] = None
        self._awaiting_patch = False
        self._in_flight = 0
        self._continuous = False
        self._last_plan: Dict[str, Any] = {}
        self._debounce = QTimer(self)
        self._debounce.setSingleShot(True)
        self._debounce.setInterval(debounce_ms)
        self._debounce.timeout.connect(self._flush_params)
        self._next = QTimer(self)
        self._next.setSingleShot(True)
        self._next.timeout.connect(self._continue)
        self.session.script_status.connect(self._on_script_status)
        self.session.round_plan.connect(self._on_round_plan)
        self.session.refused.connect(self._on_refused)
        self.session.failed.connect(self.error.emit)
        self.session.stopped.connect(self._on_stopped)
        for name, slot in (("patch_status", self._on_patch_status),
                           ("restart_required", self._on_restart_required)):
            signal = getattr(self.session, name, None)
            if signal is not None:
                signal.connect(slot)

    # --- lifecycle ----------------------------------------------------------------------

    def is_active(self) -> bool:
        return self.session.is_active()

    def start(self, scenario: Path, values: Dict[str, Any], output_dir: Path,
              events: Optional[int] = None, extra_args: Sequence[str] = ()) -> bool:
        """Start the session with the Options panel's current values and run one batch."""
        if self.is_active():
            self.error.emit("a live lab is already running; stop it first")
            return False
        self._scenario = Path(scenario)
        self._extra_args = list(extra_args)
        self.output_dir = Path(output_dir)
        self.events = events
        self._sent = {name: _encode(value) for name, value in values.items()}
        self._pending = {}
        self._patches = []
        self._emit_offset = 0
        self._restarts = 0
        self._in_flight = 0
        self._last_plan = {}
        if not self._launch():
            return False
        self.info.emit(f"live lab started: {self._scenario.name} -> {self.output_dir}")
        started = self.batch()
        self._emit_status()
        return started

    def _launch(self) -> bool:
        """Start ``trech lab`` with the values last asked for and every patch sent so far."""
        assert self._scenario is not None and self.output_dir is not None
        params: List[str] = []
        for name, encoded in self._sent.items():
            params += ["--param", f"{name}={encoded}"]
        extra = list(self._extra_args)
        if self._patches:
            self.output_dir.mkdir(parents=True, exist_ok=True)
            path = self.output_dir / PATCHES_FILE
            path.write_text(json.dumps(self._patches, indent=1), encoding="utf-8")
            extra += ["--patches", str(path)]
        return bool(self.session.start(scenario=self._scenario, params=params,
                                       output_dir=self.output_dir, watch=True, extra_args=extra))

    def stop(self) -> None:
        self._debounce.stop()
        self._next.stop()
        self._pending = {}
        self._restart_pending = None
        self._continuous = False
        self.session.quit()

    def batch(self) -> bool:
        if not self.session.simulate(self.events):
            return False
        self._in_flight += 1
        return True

    def set_continuous(self, on: bool) -> None:
        """Keep running batches, one at a time, paced to the lab's target rate."""
        self._continuous = bool(on)
        if not self._continuous:
            self._next.stop()
        elif self.is_active() and not self._busy():
            self.batch()
        self._emit_status()

    @property
    def continuous(self) -> bool:
        return self._continuous

    @property
    def patches(self) -> List[Dict[str, Any]]:
        return deepcopy(self._patches)

    def _busy(self) -> bool:
        return (self._in_flight > 0 or self._restarting or self._awaiting_patch
                or self._restart_pending is not None)

    def _continue(self) -> None:
        if self._continuous and self.is_active() and not self._busy():
            self.batch()

    # --- edits --------------------------------------------------------------------------

    def values_changed(self, values: Dict[str, Any]) -> None:
        """Options-panel values; only the ones that differ from the last request are sent."""
        if not self.is_active():
            return
        for name, value in values.items():
            if self._sent.get(name) != _encode(value):
                self._pending[name] = value
            else:
                self._pending.pop(name, None)
        if self._pending:
            self._debounce.start()

    def _flush_params(self) -> None:
        if not self._pending or not self.is_active():
            return
        changes, self._pending = self._pending, {}
        # Remember what was asked; a refusal is reported and the next edit re-sends the
        # difference against what was asked, so a refused value is not retried in a loop. A
        # restart (a kernel-bound value) starts the new session with these values.
        self._sent.update({name: _encode(value) for name, value in changes.items()})
        self.info.emit("live lab: params " + _encode(changes))
        self.session.set_params(changes)
        self.batch()

    def patch(self, subtree: Dict[str, Any]) -> bool:
        """Send a config merge patch (an Inspector edit). The engine's ``lab_patch`` reply says
        whether the next batch can run on this kernel; if not, the session restarts with it."""
        if not self.is_active() or not isinstance(subtree, dict) or not subtree:
            return False
        if not self.session.patch(subtree):
            return False
        self._patches.append(deepcopy(subtree))
        self._awaiting_patch = True
        self.info.emit("live lab: patch " + ", ".join(sorted(subtree)))
        self._emit_status()
        return True

    def source_saved(self, path: Path) -> bool:
        """A saved file the active generation read: run a batch, which picks the edit up."""
        if not self.is_active() or not self._reads(Path(path)):
            return False
        self.info.emit(f"live lab: batch after saving {Path(path).name} "
                       "(the engine re-evaluates the scenario if its files changed)")
        self.batch()
        return True

    def _reads(self, path: Path) -> bool:
        script = self.session.script
        entry = self.session.scenario
        if not script or entry is None:
            return False
        base = entry.parent
        target = path.resolve()
        for key in ("sources", "data"):
            for item in script.get(key, []):
                if (base / item.get("path", "")).resolve() == target:
                    return True
        return False

    # --- restart handshake --------------------------------------------------------------

    def _on_patch_status(self, status: dict) -> None:
        self._awaiting_patch = False
        if status.get("restart_required"):
            self._schedule_restart("patch")
        else:
            self.batch()
        self._emit_status()

    def _on_restart_required(self, status: dict) -> None:
        self._schedule_restart(str(status.get("trigger", "change")))

    def _schedule_restart(self, trigger: str) -> None:
        """Restart from the event loop, not from inside the old session's output handler."""
        if self._restart_pending is None:
            self._restart_pending = trigger
            QTimer.singleShot(0, self._run_pending_restart)

    def _run_pending_restart(self) -> None:
        trigger, self._restart_pending = self._restart_pending, None
        if trigger is not None and self.is_active():
            self._restart(trigger)

    def _restart(self, trigger: str) -> bool:
        """Restart the session on a fresh kernel with the current values and patches."""
        if self._scenario is None or self.output_dir is None:
            return False
        self._restarting = True
        self._next.stop()
        self._emit_status()
        self.session.quit()
        self._in_flight = 0
        self._skip_old_emits()
        self._restarts += 1
        started = self._launch()
        self._restarting = False
        if started:
            self.info.emit(f"live lab: restarted on a fresh Geant4 kernel for a kernel-bound {trigger} "
                           f"(restart {self._restarts}, {len(self._patches)} patch(es))")
            self.restarted.emit(self._restarts)
            self.batch()
        else:
            self.error.emit(f"the restart for a kernel-bound {trigger} failed; the live lab stopped")
            self.stopped.emit(-1)
        self._emit_status()
        return started

    def _superseded(self) -> bool:
        """Output from a session a pending restart replaces: the batch queued behind the
        kernel-bound change still runs on the old kernel, and the engine refuses that change
        once more; neither is the user's result."""
        return self._restart_pending is not None or self._restarting

    def _skip_old_emits(self) -> None:
        """The emits file is appended across sessions: skip what the replaced session wrote."""
        if self.output_dir is None:
            return
        try:
            self._emit_offset = (self.output_dir / "trech_hook_emits.jsonl").stat().st_size
        except OSError:
            self._emit_offset = 0

    # --- engine output ------------------------------------------------------------------

    def _on_refused(self, message: str) -> None:
        if self._superseded():
            self.info.emit("live lab: the old kernel refused the change; restarting with it")
            return
        if not message.startswith(_REEVALUATION_REFUSALS):
            self._in_flight = max(0, self._in_flight - 1)  # the batch itself was refused
        self.error.emit(message)
        self._emit_status()

    def _on_script_status(self, status: dict) -> None:
        digest = str(status.get("sources_sha256", ""))[:12]
        self.info.emit(
            f"live lab: script generation {status.get('generation')} "
            f"({status.get('trigger', 'start')}), sources {digest}, on {script_engine(status)}")
        self.generation_changed.emit(status)
        self._emit_status()

    def _on_round_plan(self, plan: dict) -> None:
        if self._superseded():
            return  # a batch on the kernel being replaced; the restart runs a fresh one
        self._in_flight = max(0, self._in_flight - 1)
        self._last_plan = dict(plan)
        emits = self._new_run_end_emits()
        scene = self.output_dir / VIZ_SCENE_FILE if self.output_dir is not None else None
        self.batch_finished.emit({"round_plan": plan, "emits": emits,
                                  "generation": self.session.generation,
                                  "js_engine": script_engine(self.session.script),
                                  "viz_scene": str(scene) if scene is not None and scene.is_file() else None})
        if self._continuous and not self._busy():
            target = float(plan.get("target_hz") or 0.0)
            wall = float(plan.get("last_wall_seconds") or 0.0)
            delay = max(0.0, 1.0 / target - wall) if target > 0 else 0.0
            self._next.start(int(round(delay * 1000.0)))
        self._emit_status()

    def _new_run_end_emits(self) -> List[dict]:
        """onRunEnd emits appended to trech_hook_emits.jsonl since the previous batch."""
        if self.output_dir is None:
            return []
        path = self.output_dir / "trech_hook_emits.jsonl"
        try:
            with path.open("rb") as handle:
                handle.seek(0, 2)
                if handle.tell() < self._emit_offset:
                    self._emit_offset = 0  # a restarted session started the file again
                handle.seek(self._emit_offset)
                data = handle.read()
        except OSError:
            return []
        complete = data[: data.rfind(b"\n") + 1]
        self._emit_offset += len(complete)
        emits = []
        for line in complete.decode("utf-8", "replace").splitlines():
            try:
                record = json.loads(line)
            except json.JSONDecodeError:
                continue
            if isinstance(record, dict) and record.get("hook") == "onRunEnd":
                emits.append(record)
        return emits

    def _on_stopped(self, code: int) -> None:
        if self._restarting:
            return  # the old session of a restart: not a stop
        self._debounce.stop()
        self._next.stop()
        self._continuous = False
        self._in_flight = 0
        self.info.emit(f"live lab stopped (exit {code})")
        self.stopped.emit(code)
        self._emit_status()

    # --- status -------------------------------------------------------------------------

    def status(self) -> Dict[str, Any]:
        """What the status widget shows: state, script generation, engine, rate and edits."""
        if self._restarting:
            state = "restarting"
        elif not self.is_active():
            state = "stopped"
        elif self._in_flight or self._awaiting_patch:
            state = "running"
        else:
            state = "idle"
        plan = self._last_plan
        return {"state": state, "generation": self.session.generation if self.is_active() else None,
                "js_engine": script_engine(self.session.script) if self.session.script else None,
                "patches": len(self._patches), "restarts": self._restarts,
                "continuous": self._continuous,
                "achieved_hz": plan.get("achieved_hz"), "target_hz": plan.get("target_hz"),
                "planned_rounds": plan.get("planned_rounds")}

    def _emit_status(self) -> None:
        self.status_changed.emit(self.status())


def script_engine(status: Optional[dict]) -> str:
    """The JavaScript engine a lab script generation ran on, from its ``lab_script`` status.

    The engine names ``js_engine`` (e.g. ``"v8 15.9.128.11"``) only for a non-QuickJS engine, so a
    status without it ran on QuickJS.
    """
    engine = (status or {}).get("js_engine")
    return " ".join(engine.split()) if isinstance(engine, str) and engine.strip() else "QuickJS"


def describe_status(status: Dict[str, Any]) -> str:
    """One line for the status widget, e.g. ``Live lab · gen 3 · QuickJS · 9.8/10 Hz · 2 patches``."""
    if status.get("state") == "stopped":
        return "Live lab · stopped"
    parts = ["Live lab"]
    if status.get("state") == "restarting":
        parts.append("restarting")
    if status.get("generation"):
        parts.append(f"gen {status['generation']}")
    if status.get("js_engine"):
        parts.append(str(status["js_engine"]))
    achieved, target = status.get("achieved_hz"), status.get("target_hz")
    if achieved is not None:
        rate = f"{float(achieved):.1f}"
        parts.append(f"{rate}/{float(target):g} Hz" if target else f"{rate} Hz")
    if status.get("planned_rounds"):
        parts.append(f"{status['planned_rounds']} events")
    if status.get("patches"):
        parts.append(f"{status['patches']} patch{'es' if status['patches'] != 1 else ''}")
    if status.get("restarts"):
        parts.append(f"{status['restarts']} restart{'s' if status['restarts'] != 1 else ''}")
    if status.get("continuous"):
        parts.append("continuous")
    return " · ".join(parts)


def describe_batch(result: dict) -> str:
    """One console line per batch: rate, generation, engine and each onRunEnd emit's payload."""
    plan = result.get("round_plan", {})
    engine = f", {result['js_engine']}" if result.get("js_engine") else ""
    parts = [f"live lab batch (generation {result.get('generation')}{engine}): "
             f"{plan.get('planned_rounds', '?')} events, "
             f"{float(plan.get('achieved_hz') or 0.0):.2f} Hz"]
    for emit in result.get("emits", []):
        parts.append(f"{emit.get('tag')}: {_encode(emit.get('payload'))}")
    return "\n  ".join(parts)
