"""Offscreen Qt tests for the scenario browser, timeline, run-summary and emit panels.

Run with an offscreen platform so no display is needed::

    QT_QPA_PLATFORM=offscreen python tests/test_ui_panels.py

These are behavioural (tree population, activation signal, timeline enable/scrub), not pixel
tests — the wgpu viewport is exercised only through its pending-state passthrough elsewhere.
"""

from __future__ import annotations

import json
import os
import sys
import tempfile
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import numpy as np  # noqa: E402
from PySide6.QtWidgets import QApplication, QLabel  # noqa: E402

from trech_studio.render.playback import Playback, ParticleFrame  # noqa: E402
from trech_studio.engine.outputs import load_run_result  # noqa: E402
from trech_studio.engine.parameters import ScenarioParameter, inspection_from_json  # noqa: E402
from trech_studio.run_summary import build_run_summary  # noqa: E402
from trech_studio.ui.emits import EmitInspector  # noqa: E402
from trech_studio.ui.run_summary import RunSummaryPanel  # noqa: E402
from trech_studio.ui.scenarios import ScenarioBrowser  # noqa: E402
from trech_studio.ui.scenario_options import ScenarioOptions  # noqa: E402
from trech_studio.ui.timeline import Timeline  # noqa: E402

_APP = QApplication.instance() or QApplication([])


def test_viewport_avoids_native_widget_on_headless_qt(monkeypatch) -> None:
    from trech_studio.render import viewport

    def unexpected_widget(**kwargs):
        raise AssertionError("headless Qt must not construct a native viewport")

    monkeypatch.setattr(viewport, "WGPU_AVAILABLE", True)
    monkeypatch.setattr(viewport, "WgpuViewport", unexpected_widget, raising=False)
    for platform in ("offscreen", "minimal"):
        monkeypatch.setattr(QApplication, "platformName", lambda: platform)
        widget = viewport.create_viewport()
        assert platform in widget.fallback_reason
        assert "code editor" in widget.findChild(QLabel).text()


def test_scenario_browser_lists_and_prunes() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "experiments").mkdir()
        (root / "experiments" / "a.js").write_text("// a", encoding="utf-8")
        (root / "experiments" / "notes.txt").write_text("skip me", encoding="utf-8")
        for filename in ("a.view.js", "a.ui.js", "a.validation.js", "trech_library.js"):
            (root / "experiments" / filename).write_text("// companion", encoding="utf-8")
        (root / "empty_branch").mkdir()          # no scenario files -> pruned
        (root / "lab").mkdir()
        (root / "lab" / "cfg.json").write_text("{}", encoding="utf-8")

        browser = ScenarioBrowser([root])
        top = browser.tree.topLevelItem(0)
        labels = {top.child(i).text(0) for i in range(top.childCount())}
        assert "experiments" in labels
        assert "lab" in labels
        assert "empty_branch" not in labels     # pruned: holds no scenarios
        # notes.txt is not a scenario suffix, so experiments/ shows only a.js.
        exp = next(top.child(i) for i in range(top.childCount()) if top.child(i).text(0) == "experiments")
        assert exp.childCount() == 1 and exp.child(0).text(0) == "a.js"


def test_scenario_activation_emits_path() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "s.js").write_text("// s", encoding="utf-8")
        browser = ScenarioBrowser([root])
        seen = []
        browser.scenario_activated.connect(lambda p: seen.append(p))
        top = browser.tree.topLevelItem(0)
        file_item = top.child(0)
        browser.tree.itemDoubleClicked.emit(file_item, 0)
        browser.tree.itemActivated.emit(file_item, 0)
        assert len(seen) == 1
        assert Path(seen[0]).name == "s.js"


def test_scenario_browser_reads_long_descriptions_and_purity_facets() -> None:
    # Descriptions are streamed to the first code line (no 8 KiB cut), and the committed
    # purity index supplies family / recorded validation facets for the gallery filters.
    from trech_studio.ui.scenarios import ALL_FAMILIES, ANY_VALIDATION, scenario_description

    with tempfile.TemporaryDirectory() as tmp:
        repo = Path(tmp)
        scenarios = repo / "examples" / "scenarios"
        for name in ("waves", "gates", "loose"):
            (scenarios / name).mkdir(parents=True)
        filler = "".join(f"// filler line {i:04d} of a long header\n" for i in range(400))
        (scenarios / "waves" / "waves.js").write_text(
            "// Shaken glass of water.\n" + filler + "// deepword past eight KiB\nconst x = 1;\n",
            encoding="utf-8")
        (scenarios / "gates" / "gates.js").write_text("// CNT gates\nconst y = 2;\n", encoding="utf-8")
        (scenarios / "loose" / "loose.js").write_text("// no index entry\n", encoding="utf-8")
        assert len(filler) > 8192
        assert scenario_description(scenarios / "waves" / "waves.js").endswith("deepword past eight KiB")
        (repo / "docs" / "validation").mkdir(parents=True)
        (repo / "docs" / "validation" / "TRECH_current_scenarios_purity.json").write_text(json.dumps({
            "schema": "trech_scenario_purity_index_v1", "validation_git_sha": "abcdef0123",
            "scenarios": {
                "waves": {"entry": "examples/scenarios/waves/waves.js", "grade": "C",
                          "physics_status": "operator_partial", "families": ["fluid"],
                          "validation": "pass", "cases": []},
                "gates": {"entry": "examples/scenarios/gates/gates.js", "grade": "E",
                          "physics_status": "reference_only", "families": [],
                          "validation": "unvalidated", "cases": []}}}), encoding="utf-8")

        browser = ScenarioBrowser([scenarios])
        names = lambda: sorted(Path(p).name for p in browser.visible_scenarios())  # noqa: E731
        browser.set_filter("deepword")
        assert names() == ["waves.js"]
        browser.set_filter("")
        families = [browser.family_combo.itemText(i) for i in range(browser.family_combo.count())]
        statuses = [browser.status_combo.itemText(i) for i in range(browser.status_combo.count())]
        assert families == [ALL_FAMILIES, "fluid"]
        assert statuses == [ANY_VALIDATION, "pass", "unvalidated"]
        browser.set_facets(family="fluid")
        assert names() == ["waves.js"] and browser.count_label.text() == "1 of 3"
        browser.set_facets(validation="unvalidated")
        assert names() == ["gates.js"]
        browser.set_facets()
        assert names() == ["gates.js", "loose.js", "waves.js"]
        browser.set_filter("grade:c physics:operator_partial")
        assert names() == ["waves.js"]
        browser.set_filter("")
        top = browser.tree.topLevelItem(0)
        waves = next(top.child(i) for i in range(top.childCount()) if top.child(i).text(0) == "waves")
        assert "Purity grade C · validation pass (fluid) · recorded at abcdef0" in waves.child(0).toolTip(0)

    with tempfile.TemporaryDirectory() as tmp:
        # No index: the selectors stay disabled and filtering works as before.
        (Path(tmp) / "s.js").write_text("// s", encoding="utf-8")
        browser = ScenarioBrowser([Path(tmp)])
        assert not browser.family_combo.isEnabled() and not browser.status_combo.isEnabled()
        assert browser.count_label.text() == "1 scenarios"


def test_scenario_browser_filter_matches_name_folder_and_description() -> None:
    from trech_studio.ui.scenarios import scenario_description

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "cnt").mkdir()
        (root / "cnt" / "gates.js").write_text(
            "// Carbon-nanotube LOGIC gates.\n//\n// Chirality yield panel.\n"
            "TRECH_INCLUDE('x.js');\n// not part of the header: water\n", encoding="utf-8")
        (root / "fluids").mkdir()
        (root / "fluids" / "lava.js").write_text(
            "/* Lava lamp\n * thermofluid comparison */\nconst a = 1;\n", encoding="utf-8")
        (root / "fluids" / "cfg.json").write_text("{}", encoding="utf-8")

        assert scenario_description(root / "cnt" / "gates.js") == (
            "Carbon-nanotube LOGIC gates.\n\nChirality yield panel.")
        assert scenario_description(root / "fluids" / "lava.js") == "Lava lamp\nthermofluid comparison"
        assert scenario_description(root / "missing.js") == ""

        browser = ScenarioBrowser([root])
        assert browser.count_label.text() == "3 scenarios"
        names = lambda: sorted(Path(p).name for p in browser.visible_scenarios())  # noqa: E731
        browser.set_filter("chirality")            # description word
        assert names() == ["gates.js"]
        assert browser.count_label.text() == "1 of 3"
        browser.set_filter("water")                # after the header block: not indexed
        assert names() == []
        browser.set_filter("FLUIDS")               # folder, case-insensitive
        assert names() == ["cfg.json", "lava.js"]
        browser.set_filter("fluids thermofluid")   # every token must match
        assert names() == ["lava.js"]
        top = browser.tree.topLevelItem(0)
        cnt = next(top.child(i) for i in range(top.childCount()) if top.child(i).text(0) == "cnt")
        assert cnt.isHidden()                      # folder with no visible match is hidden
        assert browser.filter_edit.text() == "fluids thermofluid"

        seen = []
        browser.scenario_activated.connect(lambda p: seen.append(p))
        browser.filter_edit.returnPressed.emit()   # exactly one match -> open it
        assert [Path(p).name for p in seen] == ["lava.js"]
        browser.set_filter("fluids")
        browser.filter_edit.returnPressed.emit()   # two matches -> nothing opens
        assert len(seen) == 1

        browser.reload()                           # filter survives a refresh
        assert names() == ["cfg.json", "lava.js"]
        browser.set_filter("")
        assert names() == ["cfg.json", "gates.js", "lava.js"]
        top = browser.tree.topLevelItem(0)         # reload rebuilt the items
        assert not any(top.child(i).isHidden() for i in range(top.childCount()))
        assert browser.count_label.text() == "3 scenarios"


def test_scenario_inspection_and_typed_options() -> None:
    inspection = inspection_from_json(
        '{"config":{"run":{"nEvents":20}},"parameters":['
        '{"id":"temperature_k","type":"number","label":"Temperature",'
        '"group":"Environment","unit":"K","default":293.15,"value":293.15,'
        '"min":250,"max":350,"step":0.5},'
        '{"id":"quality","type":"choice","default":"balanced",'
        '"value":"balanced","choices":["fast","balanced","fine"]},'
        '{"id":"show_labels","type":"boolean","default":true,"value":true}'
        ']}'
    )
    assert len(inspection.parameters) == 3
    options = ScenarioOptions()
    options.set_parameters(inspection.parameters)
    assert options.values() == {
        "temperature_k": 293.15,
        "quality": "balanced",
        "show_labels": True,
    }
    options._widgets["temperature_k"].setValue(310.5)
    options._widgets["quality"].setCurrentIndex(2)
    assert options.command_args() == [
        "--param", "temperature_k=310.5",
        "--param", 'quality="fine"',
        "--param", "show_labels=true",
    ]
    # Reinspection after saving source preserves compatible user choices.
    options.set_parameters(inspection.parameters, preserve_values=True)
    assert options.values()["temperature_k"] == 310.5
    options.reset_defaults()
    assert options.values()["temperature_k"] == 293.15


def _fake_particle_playback(n_frames: int) -> Playback:
    frames = [
        ParticleFrame(time=float(i) * 0.5, positions=np.zeros((3, 3), dtype=np.float32), phase="pour")
        for i in range(n_frames)
    ]
    times = np.asarray([f.time for f in frames], dtype=np.float64)
    return Playback(kind="particles", unit="s", t_min=times[0], t_max=times[-1],
                    frames=frames, frame_times=times, label="fake")


def test_timeline_enable_and_scrub() -> None:
    tl = Timeline()
    # Empty -> disabled.
    tl.set_playback(None)
    assert not tl._play_button.isEnabled()
    assert "no playback" in tl._time_label.text()

    pb = _fake_particle_playback(5)
    seen = []
    tl.cursor_changed.connect(lambda t: seen.append(t))
    tl.set_playback(pb)
    assert tl._play_button.isEnabled() and tl._slider.isEnabled()
    # On load the cursor sits at the end (full result shown).
    assert seen and abs(seen[-1] - pb.t_max) < 1e-9
    assert "frame 5/5" in tl._time_label.text()

    # A user scrub to the middle emits the mapped cursor and updates the label.
    seen.clear()
    tl._slider.setValue(500)
    assert seen and abs(seen[-1] - (pb.t_min + 0.5 * (pb.t_max - pb.t_min))) < 1e-9
    assert "frame 3/5" in tl._time_label.text()


def test_timeline_single_frame_not_scrubbable() -> None:
    tl = Timeline()
    tl.set_playback(_fake_particle_playback(1))     # t_min == t_max
    assert not tl._slider.isEnabled()
    assert not tl._play_button.isEnabled()


def test_timeline_discloses_accelerated_physical_time() -> None:
    frame = ParticleFrame(
        time=12.0, positions=np.zeros((1, 3), dtype=np.float32),
        phase="accelerated_30c_evaporation", physical_time_s=3605.4, time_scale=545.0,
    )
    pb = Playback(
        kind="particles", unit="playback s", t_min=0.0, t_max=12.0,
        frames=[frame], frame_times=np.asarray([12.0]), time_accelerated=True,
    )
    tl = Timeline()
    tl.set_playback(pb)
    assert "physical 60.1 min" in tl._time_label.text()
    assert "545× clock" in tl._time_label.text()


# --- run summary + emit inspector ---------------------------------------------------------

_PROVENANCE = [
    {"phase": "run_start", "seed": 424242, "n_events": 100, "determinism_mode": "predictive",
     "predictive_mode": True, "physics_list": "QBBC+Optical", "geant4_version": "geant4-11-2",
     "rng_engine": "MixMaxRng", "config_hash": "df1188206ab7f5ec",
     "hooks_registered": ["onEventEnd"]},
]
_SCORES = [
    {"phase": "run_end", "seed": 424242, "n_events": 100, "determinism_mode": "predictive",
     "predictive_mode": True, "physics_list": "QBBC+Optical", "total_edep_mev": 2.1641,
     "primaries_emitted": 100, "primaries_uncollided": 42,
     "primaries_uncollided_fraction": 0.42,
     "analytic_checks": [
         {"type": "beer_lambert", "label": "Beer-Lambert transmission", "available": True,
          "measured_field": "primaries_uncollided_fraction", "classical_predicted": 0.4265,
          "geant4_measured": 0.42, "delta": -0.0065, "relative_error": -0.0152,
          "tolerance_rel": 0.05, "within_tolerance": True}],
     "analytic_checks_within_tolerance": True,
     "hook_predict_count": 240, "hook_predict_out_of_domain_count": 6,
     "hook_emit_count": 3, "hook_emit_dropped_count": 0,
     "precision_profile": "custom",
     "precision_note": "spatial/temporal axes refine the solver",
     "precision_axes": [
         {"name": "parcels", "role": "spatial", "control": "wax_representatives",
          "unit": "parcels", "value": 180.0, "baseline_value": 240.0,
          "representation_only": False, "overridden": True},
         {"name": "surface_grid", "role": "representation",
          "control": "render_surface_grid_mm", "unit": "mm", "value": 0.75,
          "baseline_value": 1.25, "representation_only": True, "overridden": False}]},
]
_EMITS = [
    {"phase": "hook_emit", "hook": "onEventEnd", "tag": "material_frame", "event_id": 0,
     "step_index": -1, "payload": {"time_s": 0.0, "positions_mm": [[0, 0, 0]] * 40}},
    {"phase": "hook_emit", "hook": "onEventEnd", "tag": "material_frame", "event_id": 1,
     "step_index": -1, "payload": {"time_s": 0.5, "positions_mm": [[0, 0, 1]] * 40}},
    {"phase": "hook_emit", "hook": "onRunEnd", "tag": "lava_lamp_summary", "event_id": -1,
     "step_index": -1, "payload": {"merges": 8, "splits": 10}},
]


def _write_run(root: Path) -> Path:
    out = root / "run"
    out.mkdir()
    def dump(name, records):
        (out / name).write_text("\n".join(json.dumps(r) for r in records) + "\n", encoding="utf-8")
    dump("trech_provenance.jsonl", _PROVENANCE)
    dump("trech_scores.jsonl", _SCORES)
    dump("trech_hook_emits.jsonl", _EMITS)
    return out


def test_run_summary_reports_provenance_gaps_and_inference() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        summary = build_run_summary(result)
        panel = RunSummaryPanel()
        panel.show_summary(summary)
        assert panel.summary() is summary

        prov = summary.section("Determinism & provenance")
        rows = {r.label: r for r in prov.rows}
        assert rows["seed"].value == "424242"
        assert rows["physics list"].value == "QBBC+Optical"
        # Predictive mode must be flagged: an inferred result is not a strict Geant4 tally.
        assert rows["determinism mode"].warn and "not strict" in rows["determinism mode"].note

        # A tallied fraction carries its labelled binomial sampling error, nothing more.
        transport = {r.label: r for r in summary.section("Primaries & transport").rows}
        assert transport["uncollided fraction"].value.startswith("0.42 ±")
        assert "binomial standard error" in transport["uncollided fraction"].note

        # The analytic check shows the GAP, not just a pass/fail.
        analytic = summary.section("Analytic cross-checks").rows[0]
        assert "classical 0.4265 vs Geant4 0.42" in analytic.value
        assert "-1.520% relative" in analytic.note and "tolerance 5.000%" in analytic.note

        # Out-of-domain inference is surfaced as a caution with its share.
        inference = {r.label: r for r in summary.section("Learned inference").rows}
        assert inference["inferences run"].value == "240"
        assert inference["out of trained domain"].warn
        assert "2.50% of inferences" in inference["out of trained domain"].value
        assert any("learned prediction" in c for c in summary.caveats)


def test_run_summary_reports_precision_axes_not_one_quality_number() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        summary = build_run_summary(load_run_result(_write_run(Path(tmp))))
        section = summary.section("Precision profile")
        rows = {r.label: r for r in section.rows}
        # A half-followed rung is reported as custom, with the reason.
        assert rows["profile"].value == "custom"
        assert "overrode the profile" in rows["profile"].note
        # Each axis says what it changed, in its own unit, against the reference.
        assert rows["parcels"].value == "180 parcels"
        assert "role spatial" in rows["parcels"].note
        assert "balanced reference 240" in rows["parcels"].note
        assert "overridden" in rows["parcels"].note
        # A display axis can never read as improved physics.
        assert "REPRESENTATION ONLY" in rows["surface_grid"].note


def test_run_summary_reads_event_deposit_shape_verbatim() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        # Runs recorded before the shape observables existed show no such section.
        assert build_run_summary(load_run_result(_write_run(Path(tmp)))).section(
            "Event deposit distribution") is None

    shape = {"system_event_count": 2000, "system_event_edep_mean_mev": 0.0127,
             "system_event_edep_stderr_mev": 0.00041, "system_event_edep_stddev_mev": 0.0184,
             "system_event_edep_min_mev": 0.0, "system_event_edep_max_mev": 0.1,
             "system_event_edep_zero_fraction": 0.421, "system_event_edep_shape_defined": True,
             "system_event_edep_skewness": 2.59, "system_event_edep_excess_kurtosis": 9.06}
    for defined in (True, False):
        with tempfile.TemporaryDirectory() as tmp:
            run = _write_run(Path(tmp))
            record = dict(_SCORES[0], **shape)
            if not defined:
                record.update(system_event_edep_shape_defined=False,
                              system_event_edep_skewness=None,
                              system_event_edep_excess_kurtosis=None)
            (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
            section = build_run_summary(load_run_result(run)).section("Event deposit distribution")
            rows = {r.label: r for r in section.rows}
            assert rows["mean deposit (MeV)"].value == "0.0127 ± 0.00041"
            assert rows["zero-deposit fraction"].value == "0.421"
            assert rows["max deposit (MeV)"].value == "0.1"
            # No class split in this record → no split row (runs before 2026-11-14).
            assert "deposit by stepping particle (MeV/event)" not in rows
            if defined:
                assert rows["skewness"].value == "2.59"
                assert rows["excess kurtosis"].value == "9.06"
                assert "shape" not in rows
            else:
                assert "skewness" not in rows and rows["shape"].warn
                assert rows["shape"].value == "not defined"

    with tempfile.TemporaryDirectory() as tmp:
        run = _write_run(Path(tmp))
        record = dict(_SCORES[0], **shape, system_event_edep_species={
            "electron": {"mean_mev": 0.012545}, "gamma": {"mean_mev": 1.1816e-05},
            "positron": {"mean_mev": 0.0}})
        (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
        rows = {r.label: r for r in build_run_summary(load_run_result(run)).section(
            "Event deposit distribution").rows}
        assert (rows["deposit by stepping particle (MeV/event)"].value
                == "gamma 1.182e-05, electron 0.01255")


def test_run_summary_reads_event_multiplicity_verbatim() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        # Runs recorded before the multiplicity observables existed show no such section.
        assert build_run_summary(load_run_result(_write_run(Path(tmp)))).section(
            "Event multiplicity") is None

    multiplicity = {
        "system_event_count": 20000, "system_event_secondaries_mean": 0.8718,
        "system_event_secondaries_stderr": 0.00712, "system_event_secondaries_stddev": 1.007,
        "system_event_secondaries_min": 0.0, "system_event_secondaries_max": 8.0,
        "system_event_secondaries_zero_fraction": 0.4341,
        "system_event_secondaries_dispersion_index": 1.1635,
        "system_event_secondaries_shape_defined": True,
        "system_event_secondaries_skewness": 1.4956,
        "system_event_secondaries_excess_kurtosis": 3.2626,
        "system_event_track_length_mean_mm": 190.37, "system_event_track_length_stderr_mm": 0.19,
        "system_event_track_length_min_mm": 55.43, "system_event_track_length_max_mm": 367.33,
        "system_event_track_length_zero_fraction": 0.0,
        "system_event_track_length_species": {"gamma": {"mean_mm": 190.35},
                                              "electron": {"mean_mm": 0.010659},
                                              "positron": {"mean_mm": 0.0}},
        "system_event_secondaries_electron_mean": 0.8718,
        "system_event_secondaries_electron_stderr": 0.00712,
        "system_event_secondaries_electron_max": 8.0,
        "system_event_secondaries_electron_zero_fraction": 0.4341,
        "system_event_secondaries_positron_mean": 0.0,
        "system_event_secondaries_positron_max": 0.0,
        "system_event_secondaries_positron_zero_fraction": 1.0,
    }
    for defined in (True, False):
        with tempfile.TemporaryDirectory() as tmp:
            run = _write_run(Path(tmp))
            record = dict(_SCORES[0], **multiplicity)
            if not defined:
                record.update(system_event_secondaries_shape_defined=False,
                              system_event_secondaries_skewness=None,
                              system_event_secondaries_excess_kurtosis=None,
                              system_event_secondaries_dispersion_index=None)
            (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
            section = build_run_summary(load_run_result(run)).section("Event multiplicity")
            rows = {r.label: r for r in section.rows}
            assert rows["mean secondaries per event"].value == "0.8718 ± 0.0071"
            assert rows["zero-secondary fraction"].value == "0.4341"
            assert rows["max secondaries"].value == "8"
            assert rows["mean track length per event (mm)"].value == "190.37 ± 0.19"
            assert (rows["track length by stepping particle (mm/event)"].value
                    == "gamma 190.3, electron 0.01066")
            # Species rows are read verbatim; absent species are not listed as zero.
            assert rows["electron secondaries per event"].value == "0.8718 ± 0.0071"
            assert "56.6% of events" in rows["electron secondaries per event"].note
            assert "positron secondaries per event" not in rows
            if defined:
                assert rows["dispersion index (var/mean)"].value == "1.1635"
                assert rows["skewness"].value == "1.4956"
                assert "shape" not in rows
            else:
                # An undefined dispersion (zero mean) is omitted, never shown as 0.
                assert "dispersion index (var/mean)" not in rows
                assert "skewness" not in rows and rows["shape"].warn



def test_run_summary_lists_engine_event_histograms_verbatim() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        # Runs recorded before the engine binned per-event values show no histogram.
        summary = build_run_summary(load_run_result(_write_run(Path(tmp))))
        assert summary.section("Event deposit histogram") is None
        assert summary.section("Secondary multiplicity histogram") is None
        assert summary.section("Event track length histogram") is None

    # Excerpt of a 100 keV Beer-Lambert run's engine histograms (2026-11-11).
    histograms = {
        "system_event_count": 20000,
        "system_event_edep_histogram": {
            "scheme": "log10", "bins_per_decade": 10, "low_mev": 1e-06, "high_mev": 1e6,
            "zero_count": 8644, "underflow_count": 0, "overflow_count": 0,
            "edges_mev": [0.0630957344480193, 0.07943282347242814, 0.1, 0.12589254117941673],
            "counts": [10900, 0, 456],
        },
        "system_event_secondaries_histogram": {
            "scheme": "integer_then_log2", "exact_below": 16, "overflow_at": 2147483648,
            "overflow_count": 0, "edges": [0, 1, 2, 16, 32], "counts": [8682, 7193, 4125, 0],
        },
        "system_event_track_length_histogram": {
            "scheme": "log10", "bins_per_decade": 10, "low_mm": 1e-06, "high_mm": 1e6,
            "zero_count": 0, "underflow_count": 0, "overflow_count": 0,
            "edges_mm": [158.48931924611142, 199.52623149688787, 251.18864315095797],
            "counts": [13526, 6474],
        },
        # Per-species split: all secondaries are electrons; gamma never produced.
        "system_event_secondaries_electron_histogram": {
            "scheme": "integer_then_log2", "exact_below": 16, "overflow_at": 2147483648,
            "overflow_count": 0, "edges": [0, 1, 2, 16], "counts": [8682, 7193, 4125],
        },
        "system_event_secondaries_gamma_histogram": {
            "scheme": "integer_then_log2", "exact_below": 16, "overflow_at": 2147483648,
            "overflow_count": 0, "edges": [0, 1], "counts": [20000],
        },
    }
    with tempfile.TemporaryDirectory() as tmp:
        run = _write_run(Path(tmp))
        record = dict(_SCORES[0], **histograms)
        (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
        summary = build_run_summary(load_run_result(run))
        deposit = {r.label: r for r in summary.section("Event deposit histogram").rows}
        assert deposit["exactly zero"].value == "8644"
        assert "43.2% of events" in deposit["exactly zero"].note
        # Empty bins inside the populated span stay listed; edges are the engine's.
        assert deposit["[0.0794328, 0.1) MeV"].value == "0"
        assert deposit["[0.1, 0.125893) MeV"].value.startswith("456 ")
        assert deposit["[0.0630957, 0.0794328) MeV"].value == "10900 " + "█" * 20
        # Zero under/overflow slots are not listed as rows.
        assert "below lowest bin" not in deposit and "above highest bin" not in deposit
        secondaries = {r.label: r for r in summary.section(
            "Secondary multiplicity histogram").rows}
        assert secondaries["0"].value.startswith("8682 ")
        assert secondaries["2–15"].value.startswith("4125 ")
        assert secondaries["16–31"].value == "0"
        assert "exactly zero" not in secondaries
        electrons = {r.label: r for r in summary.section(
            "Secondary multiplicity histogram · electron secondaries").rows}
        assert electrons["2–15"].value.startswith("4125 ")
        # A species Geant4 never produced gets no section of zeros.
        assert summary.section("Secondary multiplicity histogram · gamma secondaries") is None
        lengths = {r.label: r for r in summary.section("Event track length histogram").rows}
        assert lengths["[158.489, 199.526) mm"].value == "13526 " + "█" * 20
        assert "67.6% of events" in lengths["[158.489, 199.526) mm"].note
        assert lengths["exactly zero"].note == "0% of events; events whose tracks took no step length"

    # A histogram whose edges do not match its counts is flagged, not drawn.
    with tempfile.TemporaryDirectory() as tmp:
        run = _write_run(Path(tmp))
        broken = json.loads(json.dumps(histograms))
        broken["system_event_edep_histogram"]["edges_mev"].pop()
        record = dict(_SCORES[0], **broken)
        (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
        rows = build_run_summary(load_run_result(run)).section("Event deposit histogram").rows
        assert len(rows) == 1 and rows[0].warn and rows[0].value == "malformed"



def test_run_summary_lists_per_volume_event_deposit() -> None:
    from trech_studio.engine.outputs import load_run_result
    from trech_studio.run_summary import build_run_summary

    with tempfile.TemporaryDirectory() as tmp:
        assert build_run_summary(load_run_result(_write_run(Path(tmp)))).section(
            "Per-volume event deposit") is None

    shapes = {
        "phantom": {"mean_mev": 0.28465, "stderr_mev": 0.020024, "max_mev": 1.2043,
                    "zero_fraction": 0.585, "shape_defined": True, "skewness": 0.9592,
                    # Stepping-particle split (400-event assembly, 2026-11-14).
                    "species": {"electron": {"mean_mev": 0.28464},
                                "gamma": {"mean_mev": 6.8843e-06},
                                "positron": {"mean_mev": 0.0}}},
        "cell_1_1_0": {"mean_mev": 0.013444, "stderr_mev": 0.004009, "max_mev": 0.80509,
                       "zero_fraction": 0.96, "shape_defined": True, "skewness": 7.282},
        "nai_2": {"mean_mev": 0.0, "stderr_mev": 0.0, "max_mev": 0.0, "zero_fraction": 1.0,
                  "shape_defined": False, "skewness": None},
    }
    with tempfile.TemporaryDirectory() as tmp:
        run = _write_run(Path(tmp))
        record = dict(_SCORES[0], volume_event_edep=shapes)
        (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
        section = build_run_summary(load_run_result(run)).section("Per-volume event deposit")
        labels = [r.label for r in section.rows]
        # Hit volumes only, largest mean first; the unhit tube is counted in the note.
        assert labels == ["phantom mean (MeV/event)", "cell_1_1_0 mean (MeV/event)"]
        assert section.rows[0].value == "0.28465 ± 0.02"
        assert "41.5% of events deposit" in section.rows[0].note
        assert section.rows[0].note.endswith(
            "by stepping particle (MeV): gamma 6.884e-06, electron 0.2846")
        assert "by stepping particle" not in section.rows[1].note
        assert "1 scored volume(s) received no deposit" in section.note
        assert build_run_summary(load_run_result(run)).section(
            "Per-volume track length and secondaries") is None

    # Per-volume step length and created secondaries (400-event assembly, 2026-11-12).
    lengths = {
        "phantom": {"mean_mm": 83.866, "stderr_mm": 1.6528, "max_mm": 365.95,
                    "zero_fraction": 0.0625,
                    "species": {"gamma": {"mean_mm": 82.746}, "electron": {"mean_mm": 1.1205}}},
        "cell_1_1_0": {"mean_mm": 4.2529, "stderr_mm": 0.11729, "max_mm": 16.374,
                       "zero_fraction": 0.1875},
        "nai_9": {"mean_mm": 0.0, "stderr_mm": 0.0, "max_mm": 0.0, "zero_fraction": 1.0},
    }
    created = {"phantom": {"mean": 0.6725, "max": 11.0,
                           "species": {"electron": {"mean": 0.655}, "gamma": {"mean": 0.0175},
                                       "positron": {"mean": 0.0}}},
               "cell_1_1_0": {"mean": 0.035, "max": 2.0}}
    with tempfile.TemporaryDirectory() as tmp:
        run = _write_run(Path(tmp))
        record = dict(_SCORES[0], volume_event_track_length=lengths,
                      volume_event_secondaries=created)
        (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
        section = build_run_summary(load_run_result(run)).section(
            "Per-volume track length and secondaries")
        assert [r.label for r in section.rows] == [
            "phantom track length (mm/event)", "cell_1_1_0 track length (mm/event)"]
        assert section.rows[0].value == "83.866 ± 1.7"
        assert "93.8% of events step here" in section.rows[0].note
        assert "by stepping particle (mm): gamma 82.75, electron 1.121" in section.rows[0].note
        assert ("secondaries created 0.6725/event (max 11): gamma 0.0175, electron 0.655"
                in section.rows[0].note)
        assert section.rows[1].note.endswith("secondaries created 0.035/event (max 2)")
        assert "Nothing stepped in 1 scored volume(s)" in section.note
        # No histograms in these records → no per-volume histogram sections.
        assert not [s for s in build_run_summary(load_run_result(run)).sections
                    if "histogram ·" in s.title]


def test_run_summary_lists_per_volume_histograms_verbatim() -> None:
    from trech_studio.engine.outputs import load_run_result
    from trech_studio.run_summary import build_run_summary

    # Shapes from a 200-event assembly run (2026-11-12) with engine histograms attached.
    deposit_hist = {"scheme": "log10", "bins_per_decade": 10, "low_mev": 1e-6, "high_mev": 1e6,
                    "edges_mev": [0.1, 0.12589254117941673, 0.15848931924611134],
                    "counts": [3, 1], "zero_count": 6, "underflow_count": 0,
                    "overflow_count": 0}
    shapes = {"phantom": {"mean_mev": 0.03, "zero_fraction": 0.6, "histogram": deposit_hist},
              "nai_2": {"mean_mev": 0.0, "zero_fraction": 1.0,
                        "histogram": dict(deposit_hist, edges_mev=[], counts=[],
                                          zero_count=10)}}
    length_hist = {"scheme": "log10", "bins_per_decade": 10, "low_mm": 1e-6, "high_mm": 1e6,
                   "edges_mm": [10.0, 12.589254117941673], "counts": [9], "zero_count": 1,
                   "underflow_count": 0, "overflow_count": 0}
    lengths = {"phantom": {"mean_mm": 11.0, "zero_fraction": 0.1, "histogram": length_hist},
               "cell": {"mean_mm": 2.0, "zero_fraction": 0.5,
                        "histogram": dict(length_hist, counts=[5], zero_count=5)}}
    created = {"phantom": {"mean": 0.4, "max": 2.0, "zero_fraction": 0.7,
                           "histogram": {"scheme": "integer_then_log2", "exact_below": 16,
                                         "overflow_at": 1048576, "edges": [0, 1, 2, 3],
                                         "counts": [7, 2, 1], "overflow_count": 0}},
               "cell": {"mean": 0.0, "max": 0.0, "zero_fraction": 1.0,
                        "histogram": {"scheme": "integer_then_log2", "edges": [0, 1],
                                      "counts": [10], "overflow_count": 0}}}
    with tempfile.TemporaryDirectory() as tmp:
        run = _write_run(Path(tmp))
        record = dict(_SCORES[0], volume_event_edep=shapes, volume_event_track_length=lengths,
                      volume_event_secondaries=created)
        (run / "trech_scores.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
        summary = build_run_summary(load_run_result(run))
        titles = [s.title for s in summary.sections if "histogram ·" in s.title]
        # Hit/stepped volumes only, in table order; secondaries only where some were created.
        assert titles == ["Per-volume deposit histogram · phantom",
                          "Per-volume track length histogram · phantom",
                          "Per-volume secondaries histogram · phantom",
                          "Per-volume track length histogram · cell"]
        deposit = {r.label: r for r in summary.section(
            "Per-volume deposit histogram · phantom").rows}
        assert deposit["exactly zero"].value == "6" and "60% of events" in deposit[
            "exactly zero"].note
        assert deposit["[0.1, 0.125893) MeV"].value.startswith("3 ")
        length = {r.label: r for r in summary.section(
            "Per-volume track length histogram · cell").rows}
        assert "events that took no step here" in length["exactly zero"].note
        assert length["[10, 12.5893) mm"].value.startswith("5 ")
        born = [(r.label, r.value.split()[0]) for r in summary.section(
            "Per-volume secondaries histogram · phantom").rows]
        assert born == [("0", "7"), ("1", "2"), ("2", "1")]
        RunSummaryPanel().show_summary(summary)


def test_run_summary_lists_engine_geometry_substitutions() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        # A run whose geometry resolved as declared has no such section.
        assert build_run_summary(load_run_result(_write_run(Path(tmp)))).section(
            "Geometry resolution") is None

    geometry = {"schema": "trech_geometry_resolution_v1", "material_fallback_count": 1,
                "parent_fallback_count": 1, "volume_skipped_count": 0, "issues": [
                    {"kind": "material_fallback", "role": "world", "volume": "",
                     "requested": "air", "resolved": "G4_AIR", "reason": "unknown_material"},
                    {"kind": "parent_fallback", "role": "volume", "volume": "cell",
                     "requested": "tank", "resolved": "world",
                     "reason": "parent_not_built_yet"}]}
    with tempfile.TemporaryDirectory() as tmp:
        run = _write_run(Path(tmp))
        records = [dict(r) for r in _PROVENANCE]
        records[-1]["geometry_resolution"] = geometry
        (run / "trech_provenance.jsonl").write_text(
            "\n".join(json.dumps(r) for r in records) + "\n", encoding="utf-8")
        summary = build_run_summary(load_run_result(run))
        rows = {r.label: r for r in summary.section("Geometry resolution").rows}
        assert rows["material fallbacks"].value == "1" and rows["material fallbacks"].warn
        assert "volumes not built" not in rows  # zero counts are not shown
        assert rows["material_fallback: world"].value == "air → G4_AIR"
        assert rows["parent_fallback: cell"].note == "parent_not_built_yet"
        assert any("substituted part of the declared geometry" in c for c in summary.caveats)
        panel = RunSummaryPanel()
        panel.show_summary(summary)


def test_run_summary_shows_engine_overlap_check() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        # Older runs (no overlap block) show no section.
        assert build_run_summary(load_run_result(_write_run(Path(tmp)))).section(
            "Geometry overlap check") is None

    clean = {"schema": "trech_geometry_overlap_check_v1", "method": "geant4_solid_surface_sampling",
             "samples_per_volume": 1000, "tolerance_mm": 0.0, "volumes_checked": 20,
             "pairs_checked": 91, "overlap_count": 0, "clean": True}
    overlapping = dict(clean, overlap_count=2, clean=False)
    resolution = {"schema": "trech_geometry_resolution_v1", "material_fallback_count": 0,
                  "parent_fallback_count": 0, "volume_skipped_count": 0, "overlap_count": 2,
                  "issues": [
                      {"kind": "overlap", "role": "volume", "volume": "slab", "requested": "rod",
                       "resolved": "", "reason": "overlaps_sibling", "depth_mm": 4.9377},
                      {"kind": "overlap", "role": "volume", "volume": "bead", "requested": "slab",
                       "resolved": "", "reason": "protrudes_parent", "depth_mm": 0.997}]}
    for block, extra in ((clean, None), (overlapping, resolution)):
        with tempfile.TemporaryDirectory() as tmp:
            run = _write_run(Path(tmp))
            records = [dict(r) for r in _PROVENANCE]
            records[-1]["geometry_overlap_check"] = block
            if extra:
                records[-1]["geometry_resolution"] = extra
            (run / "trech_provenance.jsonl").write_text(
                "\n".join(json.dumps(r) for r in records) + "\n", encoding="utf-8")
            summary = build_run_summary(load_run_result(run))
            rows = {r.label: r for r in summary.section("Geometry overlap check").rows}
            assert rows["sibling pairs checked"].value == "91"
            if extra is None:
                assert rows["result"].value == "clean" and not rows["result"].warn
                assert summary.section("Geometry resolution") is None
            else:
                assert rows["result"].value == "2 overlap(s)" and rows["result"].warn
                res = {r.label: r for r in summary.section("Geometry resolution").rows}
                assert res["overlaps"].value == "2"
                assert res["overlap: slab"].value == "overlaps rod by ≥ 4.9377 mm"
                assert res["overlap: bead"].value == "protrudes from slab by ≥ 0.997 mm"
            RunSummaryPanel().show_summary(summary)


def test_run_summary_survives_an_empty_output_dir() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        summary = build_run_summary(load_run_result(Path(tmp)))
        panel = RunSummaryPanel()
        panel.show_summary(summary)
        assert summary.is_empty
        assert any("No trech_provenance.jsonl" in c for c in summary.caveats)


def test_model_manifest_displays_loaded_and_missing_snapshots() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        digest = "ab" * 32
        manifest = {"schema": "trech_model_artifacts_v1", "models": [
            {"name": "missing", "path": "missing.json", "loaded": False,
             "sha256": None, "size_bytes": None, "load_note": "cannot open model: missing.json"},
            {"name": "point<model>", "path": "replaced.json", "loaded": True,
             "sha256": digest, "size_bytes": 123, "scale": "nano", "operator_role": ""},
        ]}
        # No model file exists. The viewer must display recorded identities
        # without reopening, rehashing or inferring success from a path.
        result.provenance[0]["model_artifacts"] = manifest
        assert result.model_artifacts() == manifest
        section = build_run_summary(result).section("Model artifacts")
        rows = {row.label: row for row in section.rows}
        assert rows["missing"].value == "not loaded" and rows["missing"].warn
        assert "cannot open model" in rows["missing"].note
        assert "SHA-256" not in rows["missing"].note
        assert rows["point<model>"].value == "loaded" and not rows["point<model>"].warn
        assert digest in rows["point<model>"].note and "123 bytes" in rows["point<model>"].note
        assert "does not certify physical validity" in section.note
        panel = RunSummaryPanel()
        panel.show_summary(build_run_summary(result))
        labels = panel.findChildren(QLabel)
        assert any("point&lt;model&gt;" in label.text() for label in labels)
        assert any(digest in label.text() for label in labels)
        # Completed scores take precedence over run_start in partial/legacy
        # directories. Unknown schemas stay visible instead of guessed fields.
        result.scores[0]["model_artifacts"] = {"schema": "future", "models": []}
        row = build_run_summary(result).section("Model artifacts").rows[0]
        assert row.value == "unsupported schema" and row.warn
        del result.scores[0]["model_artifacts"]
        result.provenance.append({"phase": "run_end", "model_artifacts": {"schema": "latest", "models": []}})
        assert result.model_artifacts()["schema"] == "latest"


def test_model_manifest_links_loaded_bytes_to_stored_checkpoints() -> None:
    from trech_studio.models import parse_registry
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        stored, foreign, sidecar = "ab" * 32, "cd" * 32, "ef" * 32
        result.provenance[0]["model_artifacts"] = {"schema": "trech_model_artifacts_v1", "models": [
            {"name": "registered", "path": "store/m.json", "loaded": True, "sha256": stored},
            {"name": "committed", "path": "data/x.json", "loaded": True, "sha256": foreign},
            {"name": "torch", "path": "t.pt", "loaded": True, "sha256": foreign, "io_sidecar_sha256": sidecar},
            {"name": "missing", "path": "gone.json", "loaded": False, "sha256": None},
        ]}
        registry = parse_registry({"schema": "trech_model_registry_v1", "models": {"m": {"checkpoints": [
            {"id": "m@v2", "name": "m", "version": 2, "role": "final", "structure_id": "s1", "structure_label": "linear",
             "files": [{"format": "generic_surrogate", "path": "m.json", "sha256": stored}]}]}}}, Path(tmp))
        rows = {r.label: r for r in build_run_summary(result, registry).section("Model artifacts").rows}
        assert "stored checkpoint m@v2 (final, linear, generic_surrogate)" in rows["registered"].note
        assert "not a stored checkpoint" in rows["committed"].note
        assert f"TorchScript IO sidecar SHA-256: {sidecar}" in rows["torch"].note
        assert "checkpoint" not in rows["missing"].note, "an unloaded model is never matched"
        # Without a readable registry nothing is claimed either way.
        plain = {r.label: r for r in build_run_summary(result).section("Model artifacts").rows}
        assert "checkpoint" not in plain["registered"].note and "checkpoint" not in plain["committed"].note
        broken = parse_registry(None, Path(tmp))
        assert "checkpoint" not in {r.label: r for r in build_run_summary(result, broken)
                                    .section("Model artifacts").rows}["registered"].note


def test_model_artifact_rows_follow_a_store_change() -> None:
    """A store change after the run is loaded re-links the Model artifacts rows only; the other
    sections, the filter and the collapse choices stay."""
    from types import SimpleNamespace
    from trech_studio.models import parse_registry
    from trech_studio.ui.main_window import StudioWindow
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        stored = "ab" * 32
        result.provenance[0]["model_artifacts"] = {"schema": "trech_model_artifacts_v1", "models": [
            {"name": "registered", "path": "store/m.json", "loaded": True, "sha256": stored}]}
        empty = parse_registry({"schema": "trech_model_registry_v1", "models": {"m": {"checkpoints": [
            {"id": "m@v1", "name": "m", "version": 1, "files": [{"format": "generic_surrogate", "sha256": "00" * 32}]}]}}})
        registered = parse_registry({"schema": "trech_model_registry_v1", "models": {"m": {"checkpoints": [
            {"id": "m@v2", "name": "m", "version": 2, "role": "final", "structure_label": "linear",
             "files": [{"format": "generic_surrogate", "sha256": stored}]}]}}})
        assert empty.fingerprint() != registered.fingerprint()
        panel = RunSummaryPanel()
        summary = build_run_summary(result, empty)
        titles = [section.title for section in summary.sections]
        panel.show_summary(summary)
        assert "not a stored checkpoint" in summary.section("Model artifacts").rows[0].note
        window = SimpleNamespace(_loaded_run=result, run_summary=panel)
        assert StudioWindow._refresh_model_artifacts(window, registered)
        shown = panel.summary()
        assert [section.title for section in shown.sections] == titles, "every section stays, in order"
        assert "stored checkpoint m@v2" in shown.section("Model artifacts").rows[0].note
        assert not StudioWindow._refresh_model_artifacts(SimpleNamespace(_loaded_run=None, run_summary=panel), registered)


def test_legacy_models_are_not_given_invented_hashes() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        assert result.model_artifacts() is None
        assert build_run_summary(result).section("Model artifacts") is None
        result.scores[0]["models_loaded"] = ["old_operator"]
        section = build_run_summary(result).section("Model artifacts")
        assert section.rows[0].value == "not recorded" and section.rows[0].warn
        assert section.rows[1].label == "old_operator"
        assert "byte identity not recorded" in section.rows[1].value


def test_model_manifest_displays_separate_loader_snapshots() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        digest = "cd" * 32
        result.scores[0]["model_artifacts"] = {
            "schema": "trech_model_artifacts_v1",
            "models": [{"name": "point", "loaded": True, "path": "point.json"}],
            "loaders": [
                {"loader": "optics", "path": "deleted-optics.json", "loaded": True,
                 "status": "loaded", "sha256": digest, "size_bytes": 456,
                 "load_note": "ridge model loaded"},
                {"loader": "stratifier", "path": "missing-stratifier.json", "loaded": False,
                 "status": "failed", "sha256": None, "size_bytes": None,
                 "load_note": "cannot open logistic json"},
            ],
        }
        section = build_run_summary(result).section("Model artifacts")
        rows = {row.label: row for row in section.rows}
        assert rows["point"].value == "loaded"
        optics = rows["optics loader"]
        assert optics.value == "loaded" and not optics.warn
        assert digest in optics.note and "456 bytes" in optics.note
        assert "deleted-optics.json" in optics.note
        stratifier = rows["stratifier loader"]
        assert stratifier.value == "failed" and stratifier.warn
        assert "cannot open logistic json" in stratifier.note
        assert "SHA-256" not in stratifier.note
        # Both files are absent: all displayed identities must be recorded facts.
        assert not (Path(tmp) / "deleted-optics.json").exists()
        assert not (Path(tmp) / "missing-stratifier.json").exists()


def test_model_manifest_distinguishes_disabled_loaders_without_registry_models() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        result.scores[0]["model_artifacts"] = {
            "schema": "trech_model_artifacts_v1", "models": [],
            "loaders": [
                {"loader": "stratifier", "path": "unread.json", "loaded": False,
                 "status": "disabled_strict", "sha256": None, "size_bytes": None,
                 "load_note": "strict mode disables model loading"},
                {"loader": "optics", "path": "unused.json", "loaded": False,
                 "status": "disabled", "sha256": None, "size_bytes": None,
                 "load_note": "optics derivation disabled"},
            ],
        }
        section = build_run_summary(result).section("Model artifacts")
        rows = {row.label: row for row in section.rows}
        assert rows["stratifier loader"].value == "disabled in strict mode"
        assert rows["optics loader"].value == "disabled"
        assert all(not row.warn and "SHA-256" not in row.note for row in rows.values())
        panel = RunSummaryPanel()
        panel.show_summary(build_run_summary(result))
        assert any("disabled in strict mode" in label.text() for label in panel.findChildren(QLabel))
        # A malformed optional extension remains visible instead of raising or
        # hiding the valid registry snapshot.
        result.scores[0]["model_artifacts"]["loaders"] = {}
        section = build_run_summary(result).section("Model artifacts")
        assert section.rows[0].value == "unsupported entries" and section.rows[0].warn


def test_emit_inspector_filters_and_jumps_to_the_emitted_frame() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        panel = EmitInspector()
        panel.set_run(result)
        assert len(panel.visible_emits()) == 3

        # Tag filter (combo entries are "tag (count)"), then a payload text filter.
        panel._tag_combo.setCurrentIndex(panel._tag_combo.findData("material_frame"))
        assert [e.tag for e in panel.visible_emits()] == ["material_frame", "material_frame"]
        panel._search.setText("nothing-matches-this")
        assert panel.visible_emits() == []
        panel._search.setText("")

        # Long arrays are truncated for DISPLAY only, and say so.
        panel.select_row(0)
        assert "display-truncated" in panel._payload.toPlainText()

        # With the timeline playing this tag, the n-th emit maps to the n-th emitted frame;
        # the cursor is the frame's own engine-emitted time, never an invented one.
        pb = _fake_particle_playback(2)
        pb.source_tag = "material_frame"
        panel.set_playback(pb)
        seen = []
        panel.cursor_requested.connect(lambda t: seen.append(t))
        panel.select_row(1)
        panel._jump_to_selected()
        assert seen == [pb.frames[1].time]

        # A tag the timeline is not playing has no frame to jump to.
        panel._tag_combo.setCurrentIndex(panel._tag_combo.findData("lava_lamp_summary"))
        panel.select_row(0)
        assert not panel._jump_button.isEnabled()


def test_emit_inspector_selects_what_a_trace_record_hook_emitted() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        result = load_run_result(_write_run(Path(tmp)))
        panel = EmitInspector()
        panel.set_run(result)
        # A filter that hides the target is cleared so the emit is listed and selected.
        panel._tag_combo.setCurrentIndex(panel._tag_combo.findData("lava_lamp_summary"))
        panel._search.setText("merges")
        assert panel.select_emit("onEventEnd", 1)
        emit = panel.selected_emit()
        assert emit is not None and (emit.hook, emit.event_id) == ("onEventEnd", 1)
        assert len(panel.visible_emits()) == 3 and panel._search.text() == ""
        # No such emit: the selection stays where it was.
        assert not panel.select_emit("onEventEnd", 7) and not panel.select_emit("onStep", 0)
        assert panel.selected_emit() is emit
        # A run-level record (onRunEnd, no event) selects the emit written outside any event.
        assert panel.select_emit("onRunEnd", -1)
        assert panel.selected_emit().tag == "lava_lamp_summary"
        assert panel.selected_timeline_time() is None  # nothing plays that tag
        # With the timeline playing material_frame, the selected emit's frame time is known.
        pb = _fake_particle_playback(2)
        pb.source_tag = "material_frame"
        panel.set_playback(pb)
        assert panel.select_emit("onEventEnd", 1)
        assert panel.selected_timeline_time() == pb.frames[1].time


def test_timeline_set_cursor_rejects_times_outside_the_run() -> None:
    tl = Timeline()
    pb = _fake_particle_playback(5)
    tl.set_playback(pb)
    assert tl.set_cursor(pb.frames[2].time)
    assert abs(tl.cursor_time() - pb.frames[2].time) < 1e-9
    assert not tl.set_cursor(pb.t_max + 10.0)      # a moment this run never emitted
    assert abs(tl.cursor_time() - pb.frames[2].time) < 1e-9


def _run_all() -> int:
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_") and callable(v)]
    failures = 0
    for t in tests:
        try:
            t()
            print(f"PASS {t.__name__}")
        except Exception as exc:  # noqa: BLE001
            failures += 1
            print(f"FAIL {t.__name__}: {exc}")
    print(f"\n{len(tests) - failures}/{len(tests)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(_run_all())


def test_scenario_options_warn_about_config_keys_the_engine_ignores() -> None:
    # trech inspect reports config_unknown_keys; the options panel shows them before any run.
    inspection = inspection_from_json(json.dumps({
        "config": {}, "config_unknown_keys": ["beam.positionMm", "run.nEvent"],
        "parameters": [{"id": "n", "type": "integer", "default": 1, "value": 1}]}))
    assert inspection.unknown_keys == ("beam.positionMm", "run.nEvent")
    assert inspection_from_json('{"config":{}}').unknown_keys == ()
    try:
        inspection_from_json('{"config":{},"config_unknown_keys":[1]}')
    except ValueError:
        pass
    else:
        raise AssertionError("non-string unknown keys accepted")
    options = ScenarioOptions()
    options.set_parameters(inspection.parameters, unknown_keys=inspection.unknown_keys)
    assert "beam.positionMm, run.nEvent" in options.config_warning
    assert options.values() == {"n": 1}
    options.set_parameters((), unknown_keys=inspection.unknown_keys)
    assert "run.nEvent" in options.config_warning
    options.set_parameters(inspection.parameters)
    assert options.config_warning == ""
    # A config the engine would refuse (permissive inspect's config_error) is shown first.
    refused = inspection_from_json(json.dumps({
        "config": {"run": 5}, "config_error": "run must be an object (got number)"}))
    assert refused.config_error == "run must be an object (got number)"
    options.set_parameters((), unknown_keys=("beam.x",), config_error=refused.config_error)
    assert options.config_warning.startswith("The engine will refuse this config: run must be")
    assert "beam.x" in options.config_warning
    try:
        inspection_from_json('{"config":{},"config_error":3}')
    except ValueError:
        pass
    else:
        raise AssertionError("non-text config_error accepted")


def test_run_summary_lists_config_keys_the_engine_ignored() -> None:
    # Provenance config_unknown_keys (keys the engine's parser never read) become warned rows
    # and a caveat; runs without the field get no section.
    with tempfile.TemporaryDirectory() as tmp:
        run_dir = _write_run(Path(tmp))
        prov_path = run_dir / "trech_provenance.jsonl"
        records = [json.loads(line) for line in prov_path.read_text(encoding="utf-8").splitlines()]
        records[0]["config_unknown_keys"] = ["beam.positionMm", "run.nEvent"]
        records[0]["hook_patch_ignored_paths"] = ["beam.energyMeV"]
        prov_path.write_text("".join(json.dumps(r) + "\n" for r in records), encoding="utf-8")
        summary = build_run_summary(load_run_result(run_dir))
        rows = summary.section("Config keys the engine ignored").rows
        assert [r.label for r in rows] == ["beam.positionMm", "run.nEvent",
                                           "onInit override: beam.energyMeV"]
        assert all(r.warn for r in rows) and rows[2].value == "not applied"
        assert any("3 config key(s) were ignored" in c for c in summary.caveats)
        RunSummaryPanel().show_summary(summary)

    with tempfile.TemporaryDirectory() as tmp:
        assert build_run_summary(load_run_result(_write_run(Path(tmp)))).section(
            "Config keys the engine ignored") is None


def test_run_summary_shows_engine_geometry_refusal() -> None:
    # A geometry.refuseOn refusal writes one "geometry_refused" provenance record and no
    # scores; the summary must say no events ran and still list what Geant4 built.
    refused = {
        "phase": "geometry_refused", "config_hash": "abc", "seed": 7, "n_events": 0,
        "determinism_mode": "strict", "predictive_mode": False,
        "geometry_resolution": {
            "schema": "trech_geometry_resolution_v1", "material_fallback_count": 0,
            "parent_fallback_count": 0, "volume_skipped_count": 0, "overlap_count": 1,
            "issues": [{"kind": "overlap", "role": "volume", "volume": "a", "requested": "b",
                        "resolved": "", "reason": "overlaps_sibling", "depth_mm": 5.0}]},
        "geometry_overlap_check": {"schema": "trech_geometry_overlap_check_v1",
                                   "samples_per_volume": 1000, "tolerance_mm": 0.0,
                                   "volumes_checked": 3, "pairs_checked": 3,
                                   "overlap_count": 1, "clean": False},
        "geometry_refusal": {"schema": "trech_geometry_refusal_v1", "refuse_on": ["overlap"],
                             "refused_count": 1},
    }
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "trech_provenance.jsonl").write_text(json.dumps(refused) + "\n",
                                                           encoding="utf-8")
        summary = build_run_summary(load_run_result(Path(tmp)))
        rows = {r.label: r for r in summary.section("Geometry refusal").rows}
        assert rows["refused kinds"].value == "overlap"
        assert rows["refused issues"].value == "1" and rows["refused issues"].warn
        res = {r.label: r for r in summary.section("Geometry resolution").rows}
        assert res["overlap: a"].value == "overlaps b by ≥ 5 mm"
        assert any("refused to run" in c for c in summary.caveats)
        RunSummaryPanel().show_summary(summary)

    with tempfile.TemporaryDirectory() as tmp:
        assert build_run_summary(load_run_result(_write_run(Path(tmp)))).section(
            "Geometry refusal") is None


def test_run_summary_sections_collapse_and_filter() -> None:
    from trech_studio.run_summary import RunSummary, SummaryRow, SummarySection
    from trech_studio.ui import run_summary as panel_module

    sections = [SummarySection("Determinism & provenance", [SummaryRow("seed", "11")])]
    for volume in ("slab", "lens", "cup", "rim"):
        sections.append(SummarySection(f"Per-volume deposit histogram · {volume}",
                                       [SummaryRow("[0.1, 1) MeV", "3 ███")]))
        sections.append(SummarySection(f"Per-volume track length histogram · {volume}",
                                       [SummaryRow("[1, 10) mm", "2 ██")]))
    summary = RunSummary(output_dir="/tmp/run", sections=sections)
    panel = RunSummaryPanel()
    panel.show_summary(summary)
    assert panel_module.COLLAPSE_HISTOGRAMS_ABOVE < 8
    # Eight histogram sections: they start collapsed; the tables stay open.
    assert not panel.is_collapsed("Determinism & provenance")
    assert all(panel.is_collapsed(t) for t in panel.section_titles() if "histogram" in t)
    # The filter lists only matching titles, case-insensitively.
    panel.set_filter("SLAB")
    assert panel.visible_section_titles() == ["Per-volume deposit histogram · slab",
                                              "Per-volume track length histogram · slab"]
    # A user choice survives reopening a run, and so does the filter text.
    panel.set_collapsed("Per-volume deposit histogram · slab", False)
    panel.show_summary(summary)
    assert not panel.is_collapsed("Per-volume deposit histogram · slab")
    assert panel.is_collapsed("Per-volume track length histogram · slab")
    assert len(panel.visible_section_titles()) == 2
    panel.set_filter("")
    assert len(panel.visible_section_titles()) == len(sections)
    # Few histograms: nothing starts collapsed.
    few = RunSummaryPanel()
    few.show_summary(RunSummary(output_dir="/tmp/run", sections=sections[:3]))
    assert not any(few.is_collapsed(t) for t in few.section_titles())
    # Clicking a header toggles its section.
    header = few._sections["Determinism & provenance"][1]
    header.click()
    assert few.is_collapsed("Determinism & provenance")


def test_run_summary_filter_matches_row_content() -> None:
    """A volume named only in table rows is found too; such a section lists only its matching rows."""
    from trech_studio.run_summary import RunSummary, SummaryRow, SummarySection
    sections = [
        SummarySection("Per-volume deposit", [SummaryRow("slab", "0.28 MeV", "per event"),
                                              SummaryRow("lens", "0.01 MeV")]),
        SummarySection("Per-volume track length", [SummaryRow("lens", "4.2 mm"),
                                                   SummaryRow("cup", "0.0 mm", "never hit · slab neighbour")]),
        SummarySection("Determinism & provenance", [SummaryRow("seed", "11")]),
        SummarySection("Per-volume deposit histogram · slab", [SummaryRow("[0.1, 1) MeV", "3 ███")]),
    ]
    panel = RunSummaryPanel()
    panel.show_summary(RunSummary(output_dir="/tmp/run", sections=sections))
    panel.set_filter("slab")
    assert panel.visible_section_titles() == ["Per-volume deposit", "Per-volume track length",
                                              "Per-volume deposit histogram · slab"]
    assert [t.split()[0] for t in panel.visible_rows("Per-volume deposit")] == ["slab"]
    assert [t.split()[0] for t in panel.visible_rows("Per-volume track length")] == ["cup"], "a note matches too"
    assert len(panel.visible_rows("Per-volume deposit histogram · slab")) == 1, "a title match lists every row"
    panel.set_filter("mm")
    assert panel.visible_section_titles() == ["Per-volume track length"]
    panel.set_filter("")
    assert len(panel.visible_section_titles()) == 4 and len(panel.visible_rows("Per-volume deposit")) == 2
