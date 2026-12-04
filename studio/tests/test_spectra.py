"""Spectrum-prediction Studio extension: pure workspace model, job helpers and offscreen dock.

    QT_QPA_PLATFORM=offscreen python -m pytest tests/test_spectra.py
"""
from __future__ import annotations

import os
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PySide6.QtWidgets import QApplication  # noqa: E402

from trech_studio.engine.parameters import ScenarioParameter  # noqa: E402
from trech_studio.engine.spectra import describe_event, parse_progress, training_arguments  # noqa: E402
from trech_studio.spectra import build_spectrum_workspace, format_stage, is_spectrum_mode, plot_bounds  # noqa: E402
from trech_studio.ui.scenario_options import ScenarioOptions  # noqa: E402
from trech_studio.ui.spectra import SpectraPanel  # noqa: E402

_APP = QApplication.instance() or QApplication([])
CENTERS = [185.0, 195.0, 205.0, 215.0]


def _stage(**overrides):
    stage = {"model": "spectrum_molecular", "scale": "nano", "ran": True, "inDomain": True, "extrapolation": 0,
             "outOfDomainInputs": [], "starvedInputs": [], "jointStarved": False, "jointMeasured": True,
             "holdoutR2": -0.4, "holdoutSamples": 33}
    stage.update(overrides)
    return stage


def _record(**overrides):
    payload = {"kind": "molecule", "id": "CID931", "label": "naphthalene", "split": "test",
               "grid": {"unit": "nm", "start": 180, "stop": 220, "bins": 4, "centers": CENTERS, "kind": "uv_absorption_envelope_v1"},
               "measured": [0.1, 0.8, 0.6, 0.2], "predicted": [0.2, 0.6, 0.5, 0.3], "inference": "predicted",
               "metrics": {"rmse": 0.13, "cosine": 0.97, "measured_peak_nm": 195, "predicted_peak_nm": 195, "peak_error_nm": 0},
               "stages": [_stage(element=None)], "measured_bands": [{"wavelength_nm": 221, "log_epsilon": 5.04}],
               "sources": {"uv_text": "MAX ABSORPTION (ALCOHOL): 221 NM (LOG E= 5.04)", "uv_url": "https://pubchem"},
               "display": {"title": "naphthalene · held-out"},
               "honesty": {"statement": "Learned prediction from measured spectra (comparison only); not a Geant4 result."}}
    payload.update(overrides)
    return SimpleNamespace(tag="spectrum_prediction", payload=payload)


def _split_noise():
    return {"repeated_cv": {"repeats": 5, "folds": 5, "per_fold_rmse": {"mean": 0.336, "std": 0.011},
                            "pooled_r2": {"mean": -0.05, "std": 0.007}, "pooled_cosine": {"mean": 0.62, "std": 0.004}},
            "group_cv": {"groups": 2, "rmse": {"mean": 0.355, "std": 0.048}, "pooled_r2": -0.2,
                         "per_group": [{"group": "Halogen", "n": 4, "rmse": 0.453}, {"group": "Noble gas", "n": 5, "rmse": 0.397}]}}


def _report():
    arch = lambda name, task, cv, exported=None: {"name": name, "task": task, "family": "mlp", "note": "n",
        "exported": exported, "cv_rmse": {"mean": cv, "std": 0.01}, "cv_cosine": {"mean": 0.8, "std": 0.01},
        "family_cv_rmse": None, "test": {"n": 3, "rmse": cv + 0.01, "r2": 0.3, "cosine": 0.7, "peak_error_nm": 40}}
    return SimpleNamespace(tag="spectrum_model_report", payload={
        "ranking": {"atomic": ["atomic_mlp_tanh"], "molecular": ["molecular_mlp_cascade", "molecular_mean"]},
        "architectures": [arch("molecular_mean", "molecular", 0.25),
                          dict(arch("atomic_mlp_tanh", "atomic", 0.30, "spectrum_atomic"), split_noise=_split_noise()),
                          arch("molecular_mlp_cascade", "molecular", 0.23, "spectrum_molecular")],
        "ablation": [{"with": "molecular_mlp_cascade", "without": "molecular_mlp", "cv_rmse_delta": -0.001, "test_rmse_delta": 0.003}]})


def test_workspace_keeps_engine_values_and_null_predictions():
    strict = _record(id="Z011_Na", kind="atom", label="Na I", split="train", predicted=None, metrics=None,
                     inference="disabled_strict", measured_bands=[])
    ws = build_spectrum_workspace([_record(), strict, SimpleNamespace(tag="other", payload={})])
    assert len(ws.records) == 2
    assert ws.records[0].predicted == (0.2, 0.6, 0.5, 0.3)
    assert ws.records[0].held_out and not ws.records[1].held_out
    assert ws.records[1].predicted is None  # never filled in by Studio
    assert "no prediction (disabled_strict)" in ws.records[1].summary_line()
    assert "1 held-out" in ws.header() and "not a Geant4 result" in ws.header()
    assert plot_bounds(ws.records[0])[:2] == (185.0, 215.0)


def test_interval_is_engine_reported_and_validated():
    interval = {"lower": [0.0, 0.4, 0.3, 0.1], "upper": [0.4, 0.8, 0.7, 0.5], "half_width": [0.2] * 4, "nominal_coverage": 0.9}
    ws = build_spectrum_workspace([_record(interval=interval, interval_covered_fraction=0.75),
                                   _record(id="strict", predicted=None, metrics=None, inference="disabled_strict", interval=None)])
    first = ws.records[0].interval
    assert first.upper == (0.4, 0.8, 0.7, 0.5) and first.nominal_coverage == 0.9
    assert "90% per-bin" in first.describe() and "75% of bins" in first.describe()
    assert ws.records[1].interval is None
    assert plot_bounds(ws.records[0])[3] >= 0.8  # the band's top stays on the plot
    with pytest.raises(ValueError):
        build_spectrum_workspace([_record(interval=dict(interval, nominal_coverage=1.0))])
    with pytest.raises(ValueError):
        build_spectrum_workspace([_record(interval=dict(interval, lower=[0.5, 0.4, 0.3, 0.1], upper=[0.4, 0.8, 0.7, 0.5]))])
    # The engine's input-conditional (normalized) interval is named as such; an unknown method is refused.
    normalized = build_spectrum_workspace([_record(interval=dict(interval, method="normalized"))]).records[0].interval
    assert normalized.method == "normalized" and "scaled by the predicted intensity" in normalized.describe()
    assert first.method == "marginal" and "scaled" not in first.describe()
    with pytest.raises(ValueError):
        build_spectrum_workspace([_record(interval=dict(interval, method="ensemble"))])


def test_workspace_rejects_malformed_vectors():
    with pytest.raises(ValueError):
        build_spectrum_workspace([_record(predicted=[0.1, 0.2])])
    with pytest.raises(ValueError):
        build_spectrum_workspace([_record(measured=[0.1, float("nan"), 0.2, 0.3])])


def test_stage_badges_are_engine_flags_only():
    ws = build_spectrum_workspace([_record(stages=[
        _stage(element="H", model="spectrum_atomic", inDomain=False, outOfDomainInputs=["z"], jointStarved=True),
        _stage(jointMeasured=False, holdoutR2=None)])])
    first, second = ws.records[0].stages
    assert first.badges == ("EXTRAPOLATING", "STARVED REGION (JOINT)")
    assert second.badges == ("JOINT NOT CHECKED", "NO MEASURED ACCURACY")
    assert "out-of-domain inputs: z" in format_stage(first)
    assert "held-out R² unmeasured" in format_stage(second)


def test_leaderboard_follows_emitted_ranking():
    ws = build_spectrum_workspace([_record(), _report()])
    assert [r.name for r in ws.leaderboard] == ["atomic_mlp_tanh", "molecular_mlp_cascade", "molecular_mean"]
    assert ws.leaderboard[1].exported == "spectrum_molecular" and ws.leaderboard[1].family_cv_rmse is None
    assert ws.ablation[0]["with"] == "molecular_mlp_cascade"


def test_split_noise_is_reported_from_the_emit_only():
    ws = build_spectrum_workspace([_record(), _report()])
    atomic = next(r for r in ws.leaderboard if r.name == "atomic_mlp_tanh")
    noise = atomic.split_noise
    assert noise.repeats == 5 and noise.repeated_rmse == 0.336 and noise.repeated_pooled_r2 == -0.05
    assert noise.group_rmse == 0.355 and noise.group_pooled_r2 == -0.2
    assert noise.worst_group == ("Halogen", 4, 0.453)
    assert noise.group_text() == "0.355 (worst Halogen 0.453)" and "Noble gas (n=5)" in noise.describe()
    assert all(r.split_noise is None for r in ws.leaderboard if r.task == "molecular")
    bad = _report()
    bad.payload["architectures"][1]["split_noise"]["group_cv"]["per_group"][0]["rmse"] = None
    with pytest.raises(ValueError):
        build_spectrum_workspace([_record(), bad])


def test_mode_detection_uses_declared_schema_or_extension():
    assert is_spectrum_mode({"hooks": {"inputs": {"schema": "trech_spectrum_inputs_v1"}}}, {})
    assert is_spectrum_mode({}, {"extensions": ["spectrum_prediction"]})
    assert not is_spectrum_mode({"hooks": {"inputs": {"schema": "trech_chemistry_inputs_v1"}}}, {"extensions": []})


def test_training_job_helpers(tmp_path):
    args = training_arguments(Path("/repo"), tmp_path, offline=True, family_cv=False)
    assert args[0].endswith("projects/spectrum_prediction/bin/spectra.cjs")
    assert args[1:5] == ["all", "--studio", "--out", str(tmp_path)] and "--offline" in args and "--no-family-cv" in args
    with pytest.raises(ValueError):
        training_arguments(Path("/repo"), tmp_path, offline=True, command="rm")
    event = parse_progress('{"event":"architecture","task":"molecular","name":"m","cv_rmse":0.2,"test_rmse":0.25}')
    assert "CV RMSE 0.2000" in describe_event(event)
    assert parse_progress("plain log text") is None and parse_progress("{broken") is None


def test_spectra_panel_shows_records_and_leaderboard():
    panel = SpectraPanel()
    result = SimpleNamespace(emits=[_record(), _report(),
                                    SimpleNamespace(tag="spectrum_geant4_context", payload={"available": True,
                                        "density_g_per_cm3": 1, "mean_excitation_energy_ev": 68.4})])
    panel.show_run(result)
    assert panel.targets.count() == 1
    assert panel.leaderboard.rowCount() == 3
    assert panel.plot.record is not None and panel.plot.record.label == "naphthalene"
    text = panel.details.toPlainText()
    assert "held out from training" in text and "not a model input" in text and "PubChem statement" in text
    assert "cascade ablation" in panel.ablation.text() and "not used for ranking" in panel.ablation.text()
    headers = [panel.leaderboard.horizontalHeaderItem(j).text() for j in range(panel.leaderboard.columnCount())]
    atomic_row = next(i for i in range(3) if panel.leaderboard.item(i, 1).text() == "atomic_mlp_tanh")
    assert panel.leaderboard.item(atomic_row, headers.index("Group-CV RMSE")).text().startswith("0.355 (worst Halogen")
    assert panel.leaderboard.item(atomic_row, headers.index("Repeated-CV RMSE")).text() == "0.336 ± 0.011"
    molecular_row = next(i for i in range(3) if panel.leaderboard.item(i, 1).text() == "molecular_mean")
    assert panel.leaderboard.item(molecular_row, headers.index("Repeated-CV RMSE")).text() == "—"
    panel.plot.resize(400, 260)
    panel.plot.grab()  # paints without error, including measured-band ticks
    panel.training_finished("/tmp/run")
    assert panel.use_button.isEnabled()


def test_scenario_options_set_value_only_for_declared_controls():
    options = ScenarioOptions()
    options.set_parameters([ScenarioParameter(id="studio_mode", type="boolean", label="Studio", default=False, value=False)])
    assert options.set_value("studio_mode", True)
    assert options.values()["studio_mode"] is True
    assert not options.set_value("missing", 1)


def test_window_spectra_mode_declares_runs_and_loads_engine_output(tmp_path):
    # Real engine inspection and run; stub viewport and launcher (no GPU, no source edits).
    import json
    import subprocess
    from PySide6.QtWidgets import QWidget
    from trech_studio.ui import main_window as module
    from trech_studio.settings import StudioSettings
    root = Path(__file__).resolve().parents[2]
    binary = next((root / p for p in ("build/dev/trech", "build/rel/trech") if (root / p).is_file()), None)
    if binary is None:
        pytest.skip("built engine unavailable")

    class Viewport(QWidget):
        def set_scene(self, *_): pass
        def set_playback(self, *_): pass
        def set_render_budget(self, *_): pass
        def set_playback_time(self, *_): pass
        def set_density_display(self, *_): pass

    original = module.create_viewport
    module.create_viewport = lambda **kwargs: Viewport()
    window = None
    try:
        window = module.StudioWindow(StudioSettings(repo_root=root, engine_bin=binary))
        assert window._spectra_dock.isHidden()
        assert window._open_spectra()
        assert not window._spectra_dock.isHidden() and window.spectra.run_button.isEnabled()
        assert window.scenario_options.values()["studio_mode"] is True
        launches = []
        window._runner.run = lambda *a, **kw: launches.append((a, kw))
        window.code_editor.save = lambda: window.code_editor.current_path()
        window._run_spectra()
        assert len(launches) == 1 and "studio_mode=true" in launches[0][1]["extra_args"]
        # Leaving the scenario hides the extension again.
        window.open_scenario(root / "examples/scenarios/hello_world/hello_world.js")
        assert window._spectra_dock.isHidden()
        out = tmp_path / "run"
        subprocess.run([str(binary), "run", str(root / module.SPECTRUM_SCENARIO), "--param", "studio_mode=true",
                        "--param", 'molecule="benzene"', "--output", str(out)], cwd=root, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        window.open_output_dir(out)
        assert not window._spectra_dock.isHidden()
        assert window.spectra.targets.count() == 1 and window.spectra.leaderboard.rowCount() > 5
        record = window.spectra.workspace.records[0]
        emitted = [json.loads(line) for line in (out / "trech_hook_emits.jsonl").read_text().splitlines()]
        payload = next(e["payload"] for e in emitted if e["tag"] == "spectrum_prediction")
        assert record.label == "benzene" and list(record.predicted) == payload["predicted"]
        assert "Geant4 context" in window.spectra.details.toPlainText()
        assert window._open_spectra()
        window._use_spectrum_run(str(tmp_path / "missing"))
        assert "not a complete spectrum run" in window.spectra.status.text()
        assert window.scenario_options.values()["data_dir"] == ""
        import shutil
        shutil.copytree(root / "data/spectrum_prediction", tmp_path / "alt")
        window._use_spectrum_run(str(tmp_path / "alt"))
        assert window.scenario_options.values()["data_dir"] == str(tmp_path / "alt")
        assert window.scenario_options.values()["studio_mode"] is True
        # A trained run whose dataset no longer has the selected molecule: the choices are
        # re-inspected from the new dataset and only the stale selection is reset.
        assert window.scenario_options.set_value("molecule", "benzene")
        assert window.scenario_options.set_value("element", "He")
        assert window.scenario_options.values()["element"] == "He", window.scenario_options.values()
        shutil.copytree(root / "data/spectrum_prediction", tmp_path / "fewer")
        dataset = json.loads((tmp_path / "fewer" / "dataset.json").read_text())
        dataset["molecules"] = [m for m in dataset["molecules"] if m["name"] != "benzene"]
        (tmp_path / "fewer" / "dataset.json").write_text(json.dumps(dataset))
        window._use_spectrum_run(str(tmp_path / "fewer"))
        values = window.scenario_options.values()
        assert values["data_dir"] == str(tmp_path / "fewer") and values["molecule"] == "naphthalene"
        assert values["element"] == "He" and values["studio_mode"] is True, "valid selections are kept"
        assert [d.id for d in window.dropped_overrides] == ["molecule"]
        assert 'molecule "benzene" is not in the new dataset; reset to "naphthalene"' in window.spectra.status.text()
        molecule_box = window.scenario_options._widgets["molecule"]
        assert "benzene" not in [molecule_box.itemData(i) for i in range(molecule_box.count())]
    finally:
        if window:
            window.close()
        module.create_viewport = original


def test_ablation_text_groups_trainer_rows_by_kind():
    from trech_studio.ui.spectra import ablation_text
    rows = [{"kind": "geant4_atomic", "with": "atomic_ridge_geant4", "without": "atomic_ridge", "cv_rmse_delta": 0.03, "test_rmse_delta": 0.05},
            {"with": "molecular_mlp_cascade", "without": "molecular_mlp", "cv_rmse_delta": -0.001, "test_rmse_delta": 0.003},
            {"kind": "cascade_geant4", "with": "molecular_mlp_cascade_geant4", "without": "molecular_mlp_cascade",
             "cv_rmse_delta": -0.0009, "test_rmse_delta": -0.003}]
    text = ablation_text(rows)
    # Rows without a kind predate the Geant4 inputs and read as cascade rows; groups keep a fixed order.
    assert text.index("cascade ablation") < text.index("Geant4 atomic-input ablation") < text.index("Cascade source ablation")
    assert "atomic_ridge_geant4 vs atomic_ridge: ΔCV RMSE +0.0300" in text
    assert "molecular_mlp_cascade_geant4 vs molecular_mlp_cascade: ΔCV RMSE -0.0009" in text


def test_geant4_input_lines_describe_the_live_probe():
    from trech_studio.spectra import geant4_input_lines
    check = {"source": "live Geant4 material probe G4_C (QBBC_LIV)", "mean_excitation_energy_ev": 81.0,
             "photoabs_barn": [1.0] * 10, "max_rel_diff_vs_training_catalog": 0.0}
    atom = geant4_input_lines({"label": "C I", "geant4_atomic_inputs": check})
    assert atom == ["C: I = 81.0 eV, 10 photo-absorption cross sections (live Geant4 material probe G4_C (QBBC_LIV)); "
                    "max relative difference from the training catalogue 0.0e+00"]
    molecule = geant4_input_lines({"label": "benzene", "geant4_atomic_inputs": {"C": check, "H": dict(check, mean_excitation_energy_ev=19.2)}})
    assert [line.split(":")[0] for line in molecule] == ["C", "H"]
    assert geant4_input_lines({"label": "benzene"}) == []


def _other_report():
    """A second run: the cascade improves beyond CV noise, the mean baseline moves within it,
    the atomic model is gone and a new molecular model appears."""
    arch = lambda name, task, cv, std=0.01: {"name": name, "task": task, "family": "mlp", "note": "n", "exported": None,
        "cv_rmse": {"mean": cv, "std": std}, "family_cv_rmse": None, "test": {"rmse": cv + 0.02}}
    return SimpleNamespace(tag="spectrum_model_report", payload={
        "ranking": {"molecular": ["molecular_mlp_cascade", "molecular_gnn", "molecular_mean"]},
        "architectures": [arch("molecular_mean", "molecular", 0.255), arch("molecular_mlp_cascade", "molecular", 0.20),
                          arch("molecular_gnn", "molecular", 0.24)]})


def test_two_runs_leaderboards_compare_by_task_and_architecture():
    from trech_studio.spectra import compare_leaderboards
    base = build_spectrum_workspace([_record(), _report()]).leaderboard
    other = build_spectrum_workspace([_record(), _other_report()]).leaderboard
    rows = {(r.task, r.name): r for r in compare_leaderboards(base, other)}
    cascade = rows[("molecular", "molecular_mlp_cascade")]
    assert cascade.verdict == "better" and abs(cascade.cv_delta + 0.03) < 1e-12
    assert cascade.base_rank == 1 and cascade.other_rank == 1
    assert rows[("molecular", "molecular_mean")].verdict == "within CV noise", "0.005 is inside the 0.01 CV std"
    assert rows[("molecular", "molecular_mean")].other_rank == 3
    atomic = rows[("atomic", "atomic_mlp_tanh")]
    assert atomic.verdict == "only in base" and atomic.other_cv is None
    assert rows[("molecular", "molecular_gnn")].verdict == "only in other" and rows[("molecular", "molecular_gnn")].base_rank is None
    assert list(rows)[-1] == ("molecular", "molecular_gnn"), "the other run's new rows come last"


def test_spectra_panel_shows_a_two_run_comparison():
    panel = SpectraPanel()
    panel.show_run(SimpleNamespace(emits=[_record(), _report()]))
    assert panel.comparison.isHidden()
    assert panel.compare_with(SimpleNamespace(emits=[_record()]), "plain") == []
    assert "the other run has no leaderboard" in panel.compare_label.text()
    rows = panel.compare_with(SimpleNamespace(emits=[_record(), _other_report()]), "run B")
    assert len(rows) == 4 and not panel.comparison.isHidden()
    table = {(r[0], r[1]): r for r in panel.comparison_rows()}
    assert table[("molecular", "molecular_mlp_cascade")][6] == "-0.030"
    assert table[("molecular", "molecular_mlp_cascade")][8] == "better"
    assert table[("atomic", "atomic_mlp_tanh")][5] == "—"
    assert "Compared with run B: 1 better, 1 within CV noise, 1 only in base, 1 only in other" in panel.compare_label.text()
