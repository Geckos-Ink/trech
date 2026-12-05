"""Live scenario lab: the ``trech lab`` protocol routing and Studio's params/watch controller.

The protocol and controller checks run offline. ``test_live_lab_real_engine`` drives a real
Geant4 ``trech lab <scenario.js> --watch`` session when a built engine is available (``$TRECH_BIN``
or ``build/rel/trech``) and is skipped otherwise.
"""
from __future__ import annotations

import json
import os
import shutil
import sys
import time
from pathlib import Path
from unittest.mock import patch

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PySide6.QtCore import QObject, Signal  # noqa: E402
from PySide6.QtWidgets import QApplication, QPushButton, QWidget  # noqa: E402

from trech_studio.engine.lab import LabSession  # noqa: E402
from trech_studio.engine.live_lab import (  # noqa: E402
    PATCHES_FILE, LiveScenarioLab, describe_batch, describe_status)
from trech_studio.engine.locator import EngineLocation  # noqa: E402

# A GUI application (conftest.py creates it first): a bare QCoreApplication here would make
# later modules' widgets abort the process when the files run together.
_APP = QApplication.instance() or QApplication([])
REPO = Path(__file__).resolve().parents[2]
EXAMPLE = REPO / "examples" / "lab" / "live_hook_tuning.js"


def _collect(signal):
    seen = []
    signal.connect(seen.append)
    return seen


def test_protocol_routing_strips_prompts_and_splits_outputs():
    session = LabSession(EngineLocation(None, "missing"))
    plans, scripts, refusals, snapshots, messages = (
        _collect(session.round_plan), _collect(session.script_status), _collect(session.refused),
        _collect(session.snapshot), _collect(session.message))
    status = {"phase": "lab_script", "generation": 2, "trigger": "params",
              "sources": [{"path": "exp.js", "sha256": "ab"}]}
    session.handle_line("trech-lab> " + json.dumps(status))
    session.handle_line('trech-lab> trech-lab> {"phase":"lab_round_plan","planned_rounds":20}\r')
    session.handle_line("lab error: re-evaluation refused: restart the lab session")
    session.handle_line('{"phase":"lab_snapshot","config":{}}')
    session.handle_line("trech-lab> Scenario re-evaluated (script generation 2, params).")
    session.handle_line("trech-lab> ")
    assert scripts == [status] and session.generation == 2 and session.script == status
    assert plans == [{"phase": "lab_round_plan", "planned_rounds": 20}]
    assert refusals == ["re-evaluation refused: restart the lab session"]
    assert snapshots == [{"phase": "lab_snapshot", "config": {}}]
    assert messages == ["Scenario re-evaluated (script generation 2, params)."]


class _FakeSession(QObject):
    """Records commands; emits what a lab would print."""

    script_status = Signal(dict)
    round_plan = Signal(dict)
    patch_status = Signal(dict)
    restart_required = Signal(dict)
    refused = Signal(str)
    failed = Signal(str)
    stopped = Signal(int)

    def __init__(self):
        super().__init__()
        self.commands = []
        self.started_with = None
        self.starts = []
        self.quits = 0
        self.scenario = None
        self.script = {}
        self.active = False

    @property
    def generation(self):
        return int(self.script.get("generation", 0))

    def is_active(self):
        return self.active

    def start(self, scenario, params, output_dir, watch, extra_args=()):
        self.started_with = {"scenario": scenario, "params": list(params), "watch": watch,
                             "extra_args": list(extra_args)}
        self.starts.append(self.started_with)
        self.scenario = Path(scenario).resolve()
        self.active = True
        return True

    def patch(self, subtree):
        self.commands.append(("patch", subtree))
        return self.active

    def simulate(self, events=None):
        self.commands.append(("simulate", events))
        return True

    def set_params(self, values):
        self.commands.append(("params", dict(values)))
        return True

    def quit(self):
        self.quits += 1
        self.active = False
        self.stopped.emit(0)


def test_controller_sends_only_changed_values_and_reports_batches(tmp_path):
    scenario = tmp_path / "exp.js"
    scenario.write_text("// scenario\n", encoding="utf-8")
    (tmp_path / "helper.js").write_text("// include\n", encoding="utf-8")
    fake = _FakeSession()
    lab = LiveScenarioLab(EngineLocation(None, "missing"), session=fake, debounce_ms=0)
    batches = _collect(lab.batch_finished)
    out = tmp_path / "out"
    out.mkdir()
    assert lab.start(scenario, {"threshold": 0.5, "mode": "fast"}, out)
    assert fake.started_with["watch"] is True
    assert fake.started_with["params"] == ["--param", "threshold=0.5", "--param", 'mode="fast"']
    assert fake.commands == [("simulate", None)]

    fake.script = {"phase": "lab_script", "generation": 1,
                   "sources": [{"path": "exp.js"}, {"path": "helper.js"}],
                   "data": [{"path": "table.json"}]}
    fake.script_status.emit(fake.script)

    # Unchanged values send nothing; a slider drag sends one params command with the last value.
    lab.values_changed({"threshold": 0.5, "mode": "fast"})
    lab.values_changed({"threshold": 0.2, "mode": "fast"})
    lab.values_changed({"threshold": 0.1, "mode": "fast"})
    lab._flush_params()
    assert fake.commands[1:] == [("params", {"threshold": 0.1}), ("simulate", None)]
    lab.values_changed({"threshold": 0.1, "mode": "fast"})
    lab._flush_params()
    assert len(fake.commands) == 3

    # Only files the active generation read run a batch on save.
    assert lab.source_saved(tmp_path / "helper.js")
    assert lab.source_saved(tmp_path / "table.json")
    assert not lab.source_saved(tmp_path / "unrelated.js")
    assert fake.commands[3:] == [("simulate", None), ("simulate", None)]

    # Each batch reports the onRunEnd emits appended since the previous one.
    emits = out / "trech_hook_emits.jsonl"
    first = {"hook": "onRunEnd", "tag": "tally", "payload": {"above": 3}}
    emits.write_text(json.dumps(first) + "\n" + json.dumps({"hook": "onEventEnd", "tag": "x"}) + "\n",
                     encoding="utf-8")
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 20, "achieved_hz": 4.0})
    with emits.open("a", encoding="utf-8") as handle:
        handle.write(json.dumps({"hook": "onRunEnd", "tag": "tally", "payload": {"above": 5}}) + "\n")
        handle.write('{"hook": "onRunEnd", "tag": "partial"')  # not yet terminated
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 20, "achieved_hz": 4.0})
    assert [b["emits"][0]["payload"]["above"] for b in batches] == [3, 5]
    assert all(len(b["emits"]) == 1 and b["generation"] == 1 for b in batches)
    line = describe_batch(batches[0])
    assert "generation 1, QuickJS)" in line and "20 events" in line and 'tally: {"above":3}' in line
    assert all(b["js_engine"] == "QuickJS" for b in batches)

    # A V8 generation names its engine in the generation line and in later batches.
    infos = _collect(lab.info)
    fake.script = dict(fake.script, generation=2, js_engine="v8 15.9.128.11")
    fake.script_status.emit(fake.script)
    assert infos and infos[-1].endswith("on v8 15.9.128.11")
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 20, "achieved_hz": 4.0})
    assert batches[-1]["js_engine"] == "v8 15.9.128.11"
    assert "(generation 2, v8 15.9.128.11)" in describe_batch(batches[-1])

    lab.stop()
    assert not lab.is_active()
    lab.values_changed({"threshold": 0.3})
    assert not lab._pending


def _started_lab(tmp_path, values=None, extra_args=()):
    scenario = tmp_path / "exp.js"
    scenario.write_text("// scenario\n", encoding="utf-8")
    fake = _FakeSession()
    lab = LiveScenarioLab(EngineLocation(None, "missing"), session=fake, debounce_ms=0)
    out = tmp_path / "out"
    out.mkdir()
    assert lab.start(scenario, values or {"energy": 1.0}, out, extra_args=extra_args)
    return lab, fake, out


def _settle(seconds=0.05):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        QApplication.processEvents()
        time.sleep(0.005)


def test_protocol_routes_patch_and_restart_statuses():
    session = LabSession(EngineLocation(None, "missing"))
    patches, restarts, snapshots = (_collect(session.patch_status), _collect(session.restart_required),
                                    _collect(session.snapshot))
    session.handle_line('trech-lab> {"changed":true,"patches":2,"phase":"lab_patch","restart_required":true}')
    session.handle_line('{"changes":{"beam_energy_mev":3},"phase":"lab_restart_required","trigger":"params"}')
    assert patches == [{"changed": True, "patches": 2, "phase": "lab_patch", "restart_required": True}]
    assert restarts == [{"changes": {"beam_energy_mev": 3}, "phase": "lab_restart_required", "trigger": "params"}]
    assert snapshots == []


def test_patch_runs_a_batch_or_restarts_with_every_patch(tmp_path):
    lab, fake, out = _started_lab(tmp_path, extra_args=["--viz-all"])
    stops, restarts = _collect(lab.stopped), _collect(lab.restarted)
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 10})
    assert fake.commands == [("simulate", None)]

    # A patch the kernel accepts (event count, seed, planner) runs the next batch on it.
    assert lab.patch({"run": {"seed": 7}})
    assert lab.status()["state"] == "running"
    fake.patch_status.emit({"phase": "lab_patch", "changed": True, "patches": 1, "restart_required": False})
    assert fake.commands[1:] == [("patch", {"run": {"seed": 7}}), ("simulate", None)]
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 10})

    # A kernel-bound patch restarts the session (from the event loop) with every patch so far,
    # the same values and arguments; the old session's exit is not reported as a stop.
    assert lab.patch({"beam": {"energyMeV": 2.0}})
    fake.patch_status.emit({"phase": "lab_patch", "changed": True, "patches": 2, "restart_required": True})
    assert fake.quits == 0  # deferred: not inside the old session's output handler
    _settle()
    assert fake.quits == 1 and len(fake.starts) == 2 and not stops and restarts == [1]
    args = fake.starts[1]["extra_args"]
    assert args[:1] == ["--viz-all"] and args[-2] == "--patches"
    assert json.loads(Path(args[-1]).read_text()) == [{"run": {"seed": 7}}, {"beam": {"energyMeV": 2.0}}]
    assert Path(args[-1]) == out / PATCHES_FILE
    assert fake.starts[1]["params"] == ["--param", "energy=1.0"] and fake.starts[1]["watch"] is True
    assert fake.commands[-1] == ("simulate", None)
    status = lab.status()
    assert status["patches"] == 2 and status["restarts"] == 1 and status["state"] == "running"
    assert lab.patches == [{"run": {"seed": 7}}, {"beam": {"energyMeV": 2.0}}]
    assert not lab.patch({})

    lab.stop()
    assert stops == [0] and lab.status()["state"] == "stopped"


def test_kernel_bound_params_restart_with_the_values_asked_for(tmp_path):
    lab, fake, _out = _started_lab(tmp_path, values={"energy": 1.0, "cut": 0.5})
    lab.values_changed({"energy": 3.0, "cut": 0.5})
    lab._flush_params()
    errors, batches = _collect(lab.error), _collect(lab.batch_finished)
    fake.restart_required.emit({"phase": "lab_restart_required", "trigger": "params", "changes": {"energy": 3.0}})
    fake.refused.emit("re-evaluation refused: the re-evaluated scenario changes initialized Geant4 state")
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 10})  # the queued batch, old script
    _settle()
    assert len(fake.starts) == 2 and fake.starts[1]["params"] == ["--param", "energy=3.0", "--param", "cut=0.5"]
    assert "--patches" not in fake.starts[1]["extra_args"]
    # The old kernel's refusal and its queued batch are superseded: no error, no batch reported.
    assert errors == [] and batches == []
    # Two restart notices before the loop runs give one restart.
    fake.restart_required.emit({"phase": "lab_restart_required", "trigger": "watch"})
    fake.restart_required.emit({"phase": "lab_restart_required", "trigger": "watch"})
    _settle()
    assert len(fake.starts) == 3 and lab.status()["restarts"] == 2


def test_continuous_batches_one_at_a_time_paced_to_the_target_rate(tmp_path):
    lab, fake, out = _started_lab(tmp_path)
    batches = _collect(lab.batch_finished)
    lab.set_continuous(True)
    assert fake.commands == [("simulate", None)]  # a batch is already in flight
    (out / "trech_viz_scene.json").write_text("{}", encoding="utf-8")
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 10, "target_hz": 20,
                          "last_wall_seconds": 0.01, "achieved_hz": 100.0})
    assert batches[-1]["viz_scene"] == str(out / "trech_viz_scene.json")
    assert len(fake.commands) == 1  # the next batch waits for the rest of its 50 ms slot
    _settle(0.2)
    assert len(fake.commands) == 2
    _settle(0.1)
    assert len(fake.commands) == 2  # never more than one batch in flight
    # A refused batch frees the slot; a refused re-evaluation does not (its batch still runs).
    fake.refused.emit("re-evaluation refused: x")
    assert lab._in_flight == 1
    fake.refused.emit("This patch changes initialized Geant4 state; restart the lab session")
    assert lab._in_flight == 0
    lab.set_continuous(False)
    fake.round_plan.emit({"phase": "lab_round_plan", "planned_rounds": 10, "target_hz": 20})
    _settle(0.1)
    assert len(fake.commands) == 2 and not lab.continuous


def test_emits_restart_from_the_top_after_a_restart(tmp_path):
    lab, fake, out = _started_lab(tmp_path)
    batches = _collect(lab.batch_finished)
    emits = out / "trech_hook_emits.jsonl"
    record = {"hook": "onRunEnd", "tag": "t", "payload": {"n": 1}}
    emits.write_text(json.dumps(record) + "\n" + json.dumps(dict(record, payload={"n": 2})) + "\n", encoding="utf-8")
    fake.round_plan.emit({"phase": "lab_round_plan"})
    emits.write_text(json.dumps(dict(record, payload={"n": 3})) + "\n", encoding="utf-8")  # a new session
    fake.round_plan.emit({"phase": "lab_round_plan"})
    assert [[e["payload"]["n"] for e in b["emits"]] for b in batches] == [[1, 2], [3]]
    assert batches[0]["viz_scene"] is None


def test_status_line():
    assert describe_status({"state": "stopped"}) == "Live lab · stopped"
    line = describe_status({"state": "running", "generation": 3, "js_engine": "QuickJS", "achieved_hz": 9.84,
                            "target_hz": 10, "planned_rounds": 120, "patches": 2, "restarts": 1,
                            "continuous": True})
    assert line == "Live lab · gen 3 · QuickJS · 9.8/10 Hz · 120 events · 2 patches · 1 restart · continuous"
    assert describe_status({"state": "restarting", "patches": 1}) == "Live lab · restarting · 1 patch"


def _engine() -> Path | None:
    for candidate in (os.environ.get("TRECH_BIN"), REPO / "build" / "rel" / "trech"):
        if candidate and Path(candidate).is_file() and os.access(candidate, os.X_OK):
            return Path(candidate)
    return None


def _wait(condition, timeout=180.0):
    deadline = time.monotonic() + timeout
    while not condition():
        if time.monotonic() > deadline:
            raise AssertionError("timed out waiting for the live lab")
        QApplication.processEvents()
        time.sleep(0.01)


@pytest.mark.skipif(_engine() is None, reason="needs a built trech engine with Geant4")
def test_live_lab_real_engine(tmp_path):
    scenario = tmp_path / "live_hook_tuning.js"
    shutil.copyfile(EXAMPLE, scenario)
    lab = LiveScenarioLab(EngineLocation(_engine(), "test"), debounce_ms=0)
    batches, errors = _collect(lab.batch_finished), _collect(lab.error)
    restarts = _collect(lab.restarted)
    # Every batch rewrites the one scene file: read each when its batch arrives.
    beams = []
    lab.batch_finished.connect(lambda b: beams.append(
        json.loads(Path(b["viz_scene"]).read_text(encoding="utf-8"))["beams"][0]["energy_mev"]))
    try:
        assert lab.start(scenario, {"edep_threshold_mev": 0.5, "beam_energy_mev": 1.25},
                         tmp_path / "out", events=20, extra_args=["--viz-all"])
        _wait(lambda: len(batches) == 1)

        lab.values_changed({"edep_threshold_mev": 0.1, "beam_energy_mev": 1.25})
        lab._flush_params()
        _wait(lambda: len(batches) == 2)

        # Kernel-bound: the engine asks for a restart, the controller restarts with the values
        # asked for, and the batch queued on the old kernel is dropped rather than reported.
        lab.values_changed({"edep_threshold_mev": 0.1, "beam_energy_mev": 2.0})
        lab._flush_params()
        _wait(lambda: len(batches) == 3)

        text = scenario.read_text(encoding="utf-8")
        scenario.write_text(text.replace("batch_in_generation: batches,",
                                         "batch_in_generation: batches, edited: true,"),
                            encoding="utf-8")
        assert lab.source_saved(scenario)
        _wait(lambda: len(batches) == 4)

        # An Inspector edit of the beam: a patch the kernel cannot take, so a second restart
        # builds the kernel from the patched config and the viewport's scene carries it.
        assert lab.patch({"beam": {"energyMeV": 3.0}})
        _wait(lambda: len(batches) == 5)
        # A seed patch runs on the same kernel.
        assert lab.patch({"run": {"seed": 7}})
        _wait(lambda: len(batches) == 6)
    finally:
        lab.stop()

    payloads = [b["emits"][0]["payload"] for b in batches]
    assert [p["threshold_mev"] for p in payloads] == [0.1 if i else 0.5 for i in range(6)]
    assert [b["generation"] for b in batches[:5]] == [1, 2, 1, 2, 1]
    assert payloads[3].get("edited") is True and "edited" not in payloads[2]
    assert errors == [] and restarts == [1, 2] and len(lab.patches) == 2
    # Identical Geant4 transport across generations on one kernel: the same deposits; the
    # restarted kernel's 2 MeV beam deposits differently.
    edep = [round(p["mean_edep_mev"], 12) for p in payloads]
    assert edep[0] == edep[1] and edep[2] == edep[3] and edep[1] != edep[2]
    assert beams == [1.25, 1.25, 2.0, 2.0, 3.0, 3.0]


class _SceneViewport(QWidget):
    def __init__(self):
        super().__init__()
        self.scene = None

    def set_scene(self, value): self.scene = value
    def set_playback(self, value): pass
    def set_playback_time(self, value): pass
    def set_render_budget(self, value): pass


@pytest.mark.skipif(_engine() is None, reason="needs a built trech engine with Geant4")
def test_window_inspector_edit_patches_the_live_lab_and_redraws(tmp_path):
    """The real-time loop in the window: a live batch loads into the viewport, an Inspector beam
    edit goes to the lab as a patch (a kernel-bound one, so the lab restarts), and the next
    batch's scene, built by the engine, replaces the draft."""
    from trech_studio.settings import StudioSettings
    from trech_studio.ui import main_window as module

    scenario = tmp_path / "live_hook_tuning.js"
    shutil.copyfile(EXAMPLE, scenario)
    out = tmp_path / "out"
    with patch.object(module, "create_viewport", lambda **kwargs: _SceneViewport()):
        window = module.StudioWindow(StudioSettings(repo_root=REPO, engine_bin=_engine()))
    lab = window._live_lab
    restarts = _collect(lab.restarted)
    try:
        assert lab.start(scenario, {}, out, events=20, extra_args=["--viz-all"])
        _wait(lambda: window._live_output_loaded() and window._scene.beams)
        assert window._scene.beams[0].energy_ev == pytest.approx(1.25e6)
        assert window.inspector._editable, window.inspector._editing_reason  # the live output is editable

        panel = window.inspector
        panel.show_node("beam", "gamma")
        panel._fields["energy"].setText("3e6")
        panel.findChild(QPushButton, "apply_scene_draft").click()
        assert lab.patches and lab.patches[0]["beam"]["energyMeV"] == pytest.approx(3.0)
        assert window._scene_is_draft  # shown at once, until the engine's batch replaces it
        _wait(lambda: restarts == [1] and not window._scene_is_draft
              and window._scene.beams[0].energy_ev == pytest.approx(3e6))
        assert window.viewport.scene is window._scene
        assert window._live_status.text().startswith("Live lab")
        assert "1 patch" in window._live_status.text() and "1 restart" in window._live_status.text()
    finally:
        lab.stop()
        window.deleteLater()
        _APP.processEvents()
