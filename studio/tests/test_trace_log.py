"""Engine trace panel: the live tail of ``trech_trace.jsonl``, the level/category request for the
next run, display filtering and the attribution banner.

    QT_QPA_PLATFORM=offscreen python -m pytest studio/tests/test_trace_log.py
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PySide6.QtCore import QSettings  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

from trech_studio.engine.locator import locate_engine  # noqa: E402
from trech_studio.engine.trace_feed import (TraceFilter, TraceTail, describe, hook_attribution,  # noqa: E402
                                            parse_categories, role_attribution, summary_kind, trace_args, trace_spec)
from trech_studio.ui.trace_log import TraceLogPanel, emit_link  # noqa: E402

_APP = QApplication.instance() or QApplication([])
REPO = Path(__file__).resolve().parents[2]


def _record(seq, level="info", cat="hook", msg="m", **extra):
    return dict({"schema": "trech_trace_v1", "seq": seq, "level": level, "cat": cat, "msg": msg}, **extra)


def _settings(tmp_path):
    return QSettings(str(tmp_path / "studio.ini"), QSettings.IniFormat)


def test_tail_returns_complete_lines_and_restarts_on_truncation(tmp_path):
    path = tmp_path / "trech_trace.jsonl"
    tail = TraceTail(path)
    assert tail.poll() == []  # no file yet
    with open(path, "w") as out:
        out.write(json.dumps(_record(1)) + "\n" + json.dumps(_record(2))[:10])
    assert [r["seq"] for r in tail.poll()] == [1]
    with open(path, "a") as out:
        out.write(json.dumps(_record(2))[10:] + "\nnot json\n")
    assert [r["seq"] for r in tail.poll()] == [2]
    assert tail.bad_lines == 1
    path.write_text(json.dumps(_record(9)) + "\n")  # a new run rewrote the file
    assert [r["seq"] for r in tail.poll()] == [9]
    assert tail.resets == 1


def test_spec_args_and_filter():
    assert trace_spec("debug", ["hook", " predict "]) == "debug:hook,predict"
    assert trace_args("off", [], Path("x")) == []
    assert trace_args("trace", ["evolve"], Path("o/t.jsonl")) == ["--trace", "trace:evolve", "--trace-file", "o/t.jsonl"]
    assert parse_categories("hook; predict,, ") == ["hook", "predict"]
    with pytest.raises(ValueError):
        trace_spec("loud")
    f = TraceFilter(level="info", categories=["hook"])
    assert f.accepts(_record(1, "info", "hook"))
    assert not f.accepts(_record(2, "debug", "hook"))
    assert not f.accepts(_record(3, "info", "predict"))
    assert f.accepts(_record(4, "info", "script", severity="warn")), "warnings always pass"
    assert f.accepts(_record(5, "summary", "summary")), "the summary always passes"
    assert "onEventEnd#3" in describe(_record(6, hook="onEventEnd", event=3))


def test_panel_requests_level_filters_live_and_shows_the_verdict(tmp_path):
    panel = TraceLogPanel(settings=_settings(tmp_path), poll_ms=10)
    panel.level.setCurrentText("debug")
    panel.categories.setText("hook,predict")
    panel.categories.editingFinished.emit()
    out = tmp_path / "run"
    assert panel.command_args(out) == ["--trace", "debug:hook,predict", "--trace-file", str(out / "trech_trace.jsonl")]
    out.mkdir()
    panel.begin(out, "demo.js")
    assert panel.is_following()
    trace = out / "trech_trace.jsonl"
    with open(trace, "w") as stream:
        stream.write(json.dumps(_record(1, "debug", "hook", "onEventEnd", hook="onEventEnd", event=0,
                                        data={"emits": 1})) + "\n")
        stream.write(json.dumps(_record(2, "trace", "predict", "ctx.predict")) + "\n")
        stream.write(json.dumps(_record(3, "info", "scenario", "note")) + "\n")
    assert panel.poll() == 3
    assert panel.record_count() == 1, "trace-level and other-category records are filtered out"
    panel.level.setCurrentText("trace")
    assert panel.record_count() == 2, "raising the shown level reveals stored records"
    panel.categories.setText("")
    panel.categories.editingFinished.emit()
    assert panel.record_count() == 3
    panel.search.setText("note")
    assert panel.record_count() == 1
    panel.search.setText("")
    with open(trace, "a") as stream:
        stream.write(json.dumps(_record(4, "summary", "summary", "run attribution summary",
                                        data={"verdict": "1 of 2 ctx inference calls returned an engine result.",
                                              "models_missing": ["viscosity"]})) + "\n")
    panel.finish()
    assert not panel.is_following()
    assert "1 of 2 ctx inference calls" in panel.banner.text() and "viscosity" in panel.banner.text()
    assert panel.summary()["models_missing"] == ["viscosity"]
    # The level is remembered for the next session.
    again = TraceLogPanel(settings=_settings(tmp_path))
    assert again.requested_level() == "trace"


def _hooks(**tallies):
    return {hook: {"invocations": inv, "invocations_with_engine": eng, "emits": emits,
                   "emits_without_inference": bare} for hook, (inv, eng, emits, bare) in tallies.items()}


def test_hook_attribution_orders_unbacked_hooks_first():
    rows = hook_attribution({"hooks": _hooks(onRunStart=(1, 1, 3, 0), onEventEnd=(2, 0, 4, 4), onRunEnd=(1, 0, 0, 0))})
    assert [r["hook"] for r in rows] == ["onEventEnd", "onRunStart", "onRunEnd"]
    assert rows[0]["backed"] == 0.0 and rows[1]["backed"] == 1.0 and rows[2]["backed"] is None
    assert hook_attribution(None) == []
    assert summary_kind(_record(1, "summary", "summary", "batch attribution summary")) == "batch"
    assert summary_kind(_record(2, "summary", "summary", "run attribution summary")) == "run"
    assert summary_kind(_record(3, "info", "hook")) == ""


def test_panel_shows_batches_then_the_run_per_hook(tmp_path):
    panel = TraceLogPanel(settings=_settings(tmp_path), poll_ms=10)
    out = tmp_path / "lab"
    out.mkdir()
    panel.begin(out, "lab")
    trace = out / "trech_trace.jsonl"
    with open(trace, "w") as stream:
        stream.write(json.dumps(_record(1, "summary", "summary", "batch attribution summary",
                                        data={"batch": 1, "run_id": 0, "verdict": "first batch",
                                              "hooks": _hooks(onEventEnd=(2, 0, 4, 4))})) + "\n")
    panel.poll()
    assert panel.banner.text().startswith("Batch 1 attribution: first batch")
    assert panel.summary() is None and len(panel.batch_summaries()) == 1
    assert [r["hook"] for r in panel.hook_rows()] == ["onEventEnd"]
    with open(trace, "a") as stream:
        stream.write(json.dumps(_record(2, "summary", "summary", "batch attribution summary",
                                        data={"batch": 2, "run_id": 1, "verdict": "second batch",
                                              "hooks": _hooks(onEventEnd=(3, 3, 6, 0))})) + "\n")
        stream.write(json.dumps(_record(3, "summary", "summary", "run attribution summary",
                                        data={"batches": 2, "verdict": "whole session",
                                              "hooks": _hooks(onEventEnd=(5, 3, 10, 4))})) + "\n")
    panel.finish()
    assert panel.banner.text().startswith("Run attribution (2 batches): whole session")
    assert [panel.scope.itemText(i) for i in range(panel.scope.count())] == ["Run", "Batch 1", "Batch 2"]
    assert panel.scope.currentText() == "Run" and panel.hook_rows()[0]["emits"] == 10
    assert panel.hooks.rowCount() == 1 and panel.hooks.item(0, 5).text() == "60%"
    panel.scope.setCurrentText("Batch 2")
    assert panel.hook_rows()[0]["emits_without_inference"] == 0
    assert panel.hooks.item(0, 4).text() == "0"
    panel.clear()
    assert panel.scope.count() == 0 and panel.hooks.rowCount() == 0


_ROLES = {"validation": {"calls": {"ctx.evolveField": {"ok": 6}, "ctx.predict": {"ok": 1, "strict_null": 1}},
                          "authored": {"lamp.column": 3},
                          "totals": {"calls": 8, "engine_backed": 7, "authored_reports": 3}},
          "reference": {"calls": {}, "authored": {"beer_lambert": 1},
                        "totals": {"calls": 0, "engine_backed": 0, "authored_reports": 1}}}


def test_role_attribution_names_the_busiest_work_first():
    rows = role_attribution({"roles": _ROLES})
    assert [r["role"] for r in rows] == ["validation", "reference"]
    assert rows[0]["calls"] == 8 and rows[0]["engine_backed"] == 7 and rows[0]["authored_reports"] == 3
    assert rows[0]["detail"] == "ctx.evolveField x6, ctx.predict x2, law lamp.column x3"
    assert rows[1]["detail"] == "law beer_lambert x1"
    assert role_attribution(None) == [] and role_attribution({"hooks": {}}) == []


def test_panel_shows_roles_only_when_the_summary_has_them(tmp_path):
    panel = TraceLogPanel(settings=_settings(tmp_path))
    path = tmp_path / "trech_trace.jsonl"
    path.write_text(json.dumps(_record(1, cat="summary", msg="run", data={
        "verdict": "v", "hooks": _hooks(onEventEnd=(1, 1, 1, 0)), "roles": _ROLES})) + "\n")
    panel.load_file(path)
    assert panel.scope.currentText() == "Run"
    assert [r["role"] for r in panel.role_rows()] == ["validation", "reference"]
    assert panel.roles.rowCount() == 2 and panel.roles.item(0, 1).text() == "8"
    assert not panel.roles.isHidden()
    panel.clear()
    assert panel.roles.rowCount() == 0 and panel.roles.isHidden()


def test_a_hook_record_links_to_its_emits(tmp_path):
    assert emit_link(_record(1, hook="onEventEnd", event=3)) == ("onEventEnd", 3)
    assert emit_link(_record(1, hook="onRunEnd")) == ("onRunEnd", -1)  # run-level: event_id -1
    assert emit_link(_record(1, event=2)) is None                  # no hook
    assert emit_link(_record(1, hook="onEventEnd", event=-1)) is None
    assert emit_link(None) is None
    panel = TraceLogPanel(settings=_settings(tmp_path))
    path = tmp_path / "trech_trace.jsonl"
    path.write_text("\n".join(json.dumps(r) for r in (
        _record(1, msg="run"), _record(2, hook="onEventEnd", event=4, msg="emit"),
        _record(3, hook="onRunEnd", msg="summary"))) + "\n")
    panel.load_file(path)
    seen = []
    panel.emit_requested.connect(lambda hook, event: seen.append((hook, event)))
    panel.table.selectRow(0)
    assert not panel.show_emits.isEnabled() and panel.selected_emit_link() is None
    panel.table.selectRow(1)
    assert panel.show_emits.isEnabled()
    panel.show_emits.click()
    panel.table.selectRow(2)
    assert panel.show_emits.isEnabled()
    panel.show_emits.click()
    assert seen == [("onEventEnd", 4), ("onRunEnd", -1)]


def test_panel_off_adds_no_arguments_but_still_shows_an_inherited_trace(tmp_path):
    panel = TraceLogPanel(settings=_settings(tmp_path))
    panel.level.setCurrentText("off")
    assert panel.command_args(tmp_path) == []
    (tmp_path / "trech_trace.jsonl").write_text(json.dumps(_record(1, "trace", "predict")) + "\n")
    assert panel.load_file(tmp_path / "trech_trace.jsonl") == 1
    assert panel.record_count() == 1


def test_panel_follows_a_real_engine_run(tmp_path):
    engine = locate_engine(repo_root=REPO)
    if not engine.available:
        pytest.skip("no trech binary built")
    usage = subprocess.run([str(engine.path), "--help"], capture_output=True, text=True).stderr
    if "--trace" not in usage:
        pytest.skip(f"{engine.path} predates the engine trace; rebuild it")
    scenario = tmp_path / "logged.js"
    scenario.write_text("""
TRECH_TRACE.channel("demo").info("evaluating");
globalThis.TRECH_CONFIG = { run: { nEvents: 2, seed: 5 }, determinism: { mode: "strict" },
  hooks: { registered: ["onEventEnd"] } };
globalThis.TRECH_HOOKS = {
  onEventEnd(ctx) {
    const p = ctx.predict("absent", {});
    if (p === null) ctx.authored("fallback");
    console.log("event", ctx.event.id);
    ctx.emit("e", { id: ctx.event.id });
  },
};
""")
    panel = TraceLogPanel(settings=_settings(tmp_path))
    panel.level.setCurrentText("debug")
    out = tmp_path / "out"
    out.mkdir()
    panel.begin(out, "logged.js")
    run = subprocess.run([str(engine.path), "run", str(scenario), "--output", str(out)] + panel.command_args(out),
                         capture_output=True, text=True, timeout=300)
    assert run.returncode == 0, run.stderr[-2000:]
    panel.finish()
    cats = {panel.model.record(i)["cat"] for i in range(panel.record_count())}
    assert {"run", "demo", "console", "hook", "authored", "summary"} <= cats, cats
    assert panel.summary()["calls"]["predict"]["null_strict"] == 2
    assert len(panel.batch_summaries()) == 1 and panel.batch_summaries()[0]["batch"] == 1
    assert panel.hook_rows()[0]["hook"] == "onEventEnd" and panel.hook_rows()[0]["emits_without_inference"] == 2
    assert "TRECH trace summary" in run.stderr
    provenance = [json.loads(line) for line in (out / "trech_provenance.jsonl").read_text().splitlines() if line]
    run_end = [r for r in provenance if r["phase"] == "run_end"][-1]
    assert run_end["trace"]["schema"] == "trech_trace_ref_v1" and run_end["trace"]["batch"] == 1
    assert all("trace" not in r for r in provenance if r["phase"] != "run_end")
