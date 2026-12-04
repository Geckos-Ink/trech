"""Model browser: catalog parsing, folder scan, unnamed grouping, run join and the offscreen dialog.

    QT_QPA_PLATFORM=offscreen python -m pytest tests/test_model_catalog.py
"""
from __future__ import annotations

import hashlib
import json
import os
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PySide6.QtCore import QSettings  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

from trech_studio.engine.model_catalog import scan_models  # noqa: E402
from trech_studio.model_catalog import (  # noqa: E402
    attach_run, describe_model, entry_html, group_entries, matches_filter, outcome_decisions,
)
from trech_studio.ui.model_browser import ModelBrowser  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
_APP = QApplication.instance() or QApplication([])


def dense(inputs, outputs, widths=(4,), **extra):
    sizes = [len(inputs), *widths, len(outputs)]
    layers = []
    for i in range(len(sizes) - 1):
        layers.append({"weights": [[0.1] * sizes[i] for _ in range(sizes[i + 1])], "bias": [0.0] * sizes[i + 1],
                       "activation": "silu" if i < len(sizes) - 2 else "none"})
    return {"model": "generic_surrogate_v1", "input_features": inputs, "output_features": outputs,
            "layers": layers, **extra}


def test_dense_entry_counts_stored_weights_and_reads_context():
    data = dense(["a", "b"], ["y"], widths=(3,), scale="meso", trained_scale_bands=["meso"],
                 input_domain={"standardized_radius": [2, 2], "joint": {"centers": [[0, 0]], "radius": 1}},
                 holdout={"r2_min": 0.97, "samples": 40})
    entry = describe_model(data, Path("m.json"), "repository")
    assert entry.format == "dense"
    assert entry.parameters == 2 * 3 + 3 + 3 * 1 + 1
    assert entry.architecture == ["dense 2 → 3, silu", "dense 3 → 1"]
    assert entry.bands == ["meso"] and entry.domain == "measured per-input hull + joint reference"
    assert entry.holdout_r2 == 0.97 and entry.holdout_samples == 40


def test_v2_network_layers_and_structured_note():
    data = dense(["a", "b"], ["y"], widths=(3,))
    data["model"] = "generic_surrogate_v2"
    data["network"] = {"layers": data.pop("layers")}
    data["note"] = {"measured": True, "scope": "water"}
    entry = describe_model(data, Path("v2.json"))
    assert entry.parameters == 13 and entry.architecture[0] == "dense 2 → 3, silu"
    assert entry.note == "measured: true\nscope: water"


def test_routing_domain_is_shown():
    data = dense(["t"], ["y"], routing_domain={"features": ["melt_fraction"], "min": [0.5], "max": [1.0]})
    entry = describe_model(data, Path("melt.json"))
    assert entry.routing == [("melt_fraction", 0.5, 1.0)]
    assert "Routing domain" in entry_html(entry) and "melt_fraction 0.5 … 1" in entry_html(entry)


def test_missing_domain_and_holdout_are_stated_not_zero():
    entry = describe_model(dense(["a"], ["y"]), Path("m.json"))
    assert entry.domain.startswith("not measured")
    assert entry.holdout_r2 is None
    assert "no carried accuracy" in entry_html(entry)


def test_set_network_and_evolved_twin():
    layer = {"weights": [[1.0, 1.0]], "bias": [0.0], "activation": "none"}
    v3 = {"model": "generic_surrogate_v3", "input_features": ["m0_x", "m0_present"], "output_features": ["g"],
          "network": {"kind": "deepsets", "phi": [layer], "rho": [layer]}}
    entry = describe_model(v3, Path("set.json"))
    assert entry.format == "deepsets" and entry.parameters == 6
    assert entry.architecture[0].startswith("phi: dense 2 → 1")
    twin = {"schema": "trech_evolved_arch_v1", "input_features": ["a"], "output_features": ["y"],
            "runtime": "torchscript",
            "trained_from": {"generator": "evolvo_gfsl_nn", "parameter_count": 3368,
                             "architecture": ["v0 = input vec[1]", "out = linear(v0 -> 1)"]}}
    entry = describe_model(twin, Path("job_evolvo.arch.json"))
    assert entry.format == "torchscript" and entry.name == "job_evolvo.pt"
    assert entry.parameters == 3368 and entry.parameters_source == "recorded by generator"
    assert entry.architecture[-1] == "out = linear(v0 -> 1)"


def test_non_model_json_is_refused():
    assert describe_model({"schema": "something_else"}, Path("x.json")).error


def test_context_grouping_is_unnamed_and_shared_spaces_come_first():
    a = describe_model(dense(["t", "p"], ["y"]), Path("a.json"))
    b = describe_model(dense(["p", "t"], ["z"]), Path("b.json"))
    c = describe_model(dense(["q"], ["y"]), Path("c.json"))
    groups = group_entries([c, a, b], "context")
    assert groups[0][0] == "inputs: p, t" and [e.name for e in groups[0][1]] == ["a.json", "b.json"]
    assert groups[1][0] == "inputs: q"
    a.scale, c.trained_bands = "macro", ["nano"]
    assert [label for label, _ in group_entries([a, b, c], "scale")] == ["nano", "macro", "no scale recorded"]
    assert matches_filter(a, "macro t") and not matches_filter(a, "q")


def test_outcome_decisions_and_run_join(tmp_path):
    outcome = {"schema": "trech_arch_outcome_v1", "name": "job",
               "classic": {"model": str(tmp_path / "job.classic.json")},
               "evolvo": {"model": str(tmp_path / "job_evolvo.pt")},
               "decision": {"ok": True, "generator": "evolvo", "model": str(tmp_path / "job_evolvo.pt"),
                            "reason": "the evolved architecture beat the classic reference"}}
    decisions = outcome_decisions(outcome, tmp_path / "job.outcome.json")
    assert decisions[str(tmp_path / "job.classic.json")].role == "classic reference"
    assert decisions[str(tmp_path / "job_evolvo.pt")].role == "chosen"
    entry = describe_model(dense(["a"], ["y"]), Path("m.json"))
    entry.sha256 = "ab" * 32
    manifest = {"schema": "trech_model_artifacts_v1", "models": [
        {"name": "op", "loaded": True, "sha256": "ab" * 32, "operator_role": "thermal",
         "required_context_keys": ["melt_onset_k"]},
        {"name": "failed", "loaded": False, "sha256": None}]}
    assert attach_run([entry], manifest) == 1
    page = entry_html(entry)
    assert "Used by the loaded run" in page and "operator role: thermal" in page and "melt_onset_k" in page
    assert attach_run([entry], None) == 0 and entry.run_context is None


def test_search_report_rows_beside_the_decision(tmp_path):
    from trech_studio.engine.model_catalog import scan_models
    report = {"schema": "evolvo_search_v1", "stop_reason": "patience", "evaluations": 3, "unique_architectures": 3,
              "best": {"signature": "mlp(w=16)", "loss": 0.09, "params": 337, "score": -2.1},
              "history": [
                  {"index": 0, "generation": 0, "origin": "seed", "signature": "identity", "params": 3,
                   "loss": 0.93, "score": -0.04, "epochs": 161, "stop_reason": "plateau", "cached": False},
                  {"index": 1, "generation": 0, "origin": "seed", "signature": "mlp(w=16)", "params": 337,
                   "loss": 0.09, "score": -2.1, "epochs": 400, "stop_reason": "plateau", "cached": False},
                  {"index": 2, "generation": 1, "origin": "mutation", "signature": "<b>x</b>", "params": 65,
                   "loss": 0.16, "score": -1.7, "epochs": 90, "stop_reason": "budget", "cached": True}]}
    (tmp_path / "repo").mkdir()
    write(tmp_path / "job_evolvo.search.json", report)
    write(tmp_path / "job.classic.json", dense(["a"], ["y"]))
    write(tmp_path / "job.outcome.json", {
        "schema": "trech_arch_outcome_v1", "name": "job",
        "classic": {"model": str(tmp_path / "job.classic.json")},
        "evolvo": {"model": str(tmp_path / "job_evolvo.json"), "reported_selection_loss": 0.09,
                   "search": {"report": "job_evolvo.search.json"}},
        "decision": {"ok": True, "generator": "classic", "model": str(tmp_path / "job.classic.json"),
                     "reason": "the classic reference kept"}})
    scan = scan_models(tmp_path / "repo", None, [tmp_path])
    entry = next(e for e in scan.entries if e.path.name == "job.classic.json")
    search = entry.decisions[0].search
    assert search["evaluations"] == 3 and [r["index"] for r in search["rows"]] == [0, 1, 2]
    assert search["rows"][1]["mark"] == "selected, overall best" and search["rows"][0]["mark"] == ""
    page = entry_html(entry)
    assert "Search: 3 evaluations, 3 unique architectures, stopped by patience." in page
    assert "selected, overall best" in page and "&lt;b&gt;x&lt;/b&gt;" in page and "<b>x</b>" not in page
    # A named report that is missing is reported, not silently dropped.
    (tmp_path / "job_evolvo.search.json").unlink()
    scan = scan_models(tmp_path / "repo", None, [tmp_path])
    entry = next(e for e in scan.entries if e.path.name == "job.classic.json")
    assert entry.decisions[0].search is None and "search report not readable" in entry_html(entry)


def test_details_escape_file_text():
    entry = describe_model(dense(["<b>x</b>"], ["y"], note="<script>alert(1)</script>"), Path("m.json"))
    page = entry_html(entry)
    assert "<script>" not in page and "&lt;script&gt;" in page and "&lt;b&gt;x&lt;/b&gt;" in page


def write(path: Path, data) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, sort_keys=True))  # sorted: the schema key is not at the top
    return path


def test_scan_reads_folders_outcomes_and_hashes(tmp_path):
    repo = tmp_path / "repo"
    model = write(repo / "data" / "fam" / "a.json", dense(["t"], ["y"], widths=(64,) * 8))
    write(repo / "data" / "fam" / "notes.json", {"hello": "world"})
    (repo / "data" / "fam" / "broken.json").write_text("{\"model\": \"generic_surrogate_v1\", ")
    arch = repo / "build" / "arch"
    classic = write(arch / "job.classic.json", dense(["a"], ["y"], trained_from={"generator": "classic_native"}))
    write(arch / "job_evolvo.arch.json", {"schema": "trech_evolved_arch_v1", "input_features": ["a"],
                                          "output_features": ["y"], "trained_from": {"parameter_count": 9}})
    (arch / "job_evolvo.pt").write_bytes(b"torchscript")
    write(arch / "job.outcome.json", {"schema": "trech_arch_outcome_v1", "name": "job",
                                      "classic": {"model": str(classic)},
                                      "evolvo": {"model": str(arch / "job_evolvo.pt")},
                                      "decision": {"ok": True, "generator": "classic", "model": str(classic),
                                                   "reason": "the classic reference kept"}})
    extra = write(tmp_path / "elsewhere" / "b.json", dense(["t"], ["z"]))
    scan = scan_models(repo, None, [extra.parent])
    by_name = {e.name: e for e in scan.entries}
    assert set(by_name) == {"a.json", "job.classic.json", "job_evolvo.pt", "b.json"}
    assert scan.outcomes == 1 and len(scan.skipped) == 1 and "broken.json" in scan.skipped[0]
    assert by_name["a.json"].origin == "repository" and by_name["b.json"].origin == "folder"
    assert by_name["job.classic.json"].origin == "generated"
    assert by_name["job.classic.json"].decisions[0].role == "chosen"
    assert by_name["job_evolvo.pt"].decisions[0].role == "evolved, not chosen"
    assert by_name["job_evolvo.pt"].sha256 == hashlib.sha256(b"torchscript").hexdigest()
    assert by_name["a.json"].sha256 == hashlib.sha256(model.read_bytes()).hexdigest()


def test_repository_scan_finds_committed_models():
    scan = scan_models(REPO, None)
    formats = {e.format for e in scan.entries}
    assert len(scan.entries) >= 40 and {"dense", "deepsets"} <= formats
    assert all(e.origin == "repository" or e.origin == "generated" for e in scan.entries)


def test_browser_dialog_groups_filters_and_remembers_folders(tmp_path):
    repo = tmp_path / "repo"
    write(repo / "data" / "a.json", dense(["t", "p"], ["y"], scale="meso"))
    write(repo / "data" / "b.json", dense(["p", "t"], ["z"], scale="nano"))
    extra = write(tmp_path / "more" / "c.json", dense(["q"], ["y"]))
    settings = QSettings(str(tmp_path / "studio.ini"), QSettings.IniFormat)
    browser = ModelBrowser(repo, None, settings=settings, pick_folder=lambda: extra.parent)
    assert browser.tree.topLevelItemCount() == 1  # origin: repository only
    browser.add_folder()
    assert [Path(p) for p in settings.value("model_browser/extra_folders")] == [extra.parent]
    assert browser.tree.topLevelItemCount() == 2
    browser.group_by.setCurrentIndex(browser.group_by.findData("context"))
    top = browser.tree.topLevelItem(0)
    assert top.text(0).startswith("inputs: p, t") and top.childCount() == 2
    browser.filter.setText("nano")
    assert browser.tree.topLevelItemCount() == 1 and browser.tree.topLevelItem(0).childCount() == 1
    browser.filter.setText("")
    assert browser.select(repo / "data" / "a.json")
    assert "dense 2 → 4, silu" in browser.details.toPlainText()
    entry = browser.entry_for(str(repo / "data" / "a.json"))
    browser.set_run_manifest({"schema": "trech_model_artifacts_v1",
                              "models": [{"name": "stage", "loaded": True, "sha256": entry.sha256}]})
    assert "used by loaded run" in browser.tree.topLevelItem(0).child(0).text(0) or any(
        "used by loaded run" in browser.tree.topLevelItem(i).child(j).text(0)
        for i in range(browser.tree.topLevelItemCount())
        for j in range(browser.tree.topLevelItem(i).childCount()))
    reopened = ModelBrowser(repo, None, settings=settings, pick_folder=lambda: None)
    assert reopened.extra_folders == [extra.parent]
    reopened.forget_folders()
    assert reopened.extra_folders == [] and len(reopened.entries()) == 2


def test_loader_formats_and_sidecar_only_torchscript(tmp_path):
    """2026-12-02: ridge/logistic loader formats and `.pt` modules known only by their IO sidecar."""
    repo = tmp_path / "repo"
    write(repo / "data" / "ridge.json", {"model": "ridge_optics_n_v1", "elements": ["H", "O"],
                                         "weights": [0.1, 0.2, 0.3], "mean": [0, 0, 0], "std": [1, 1, 1],
                                         "bias": 1.3, "ridge_lambda": 1.0})
    write(repo / "data" / "strat.json", {"model": "logistic_stratifier_v1", "feature_names": ["edep", "steps"],
                                         "weights": [1.0, -1.0], "mean": [0, 0], "std": [1, 1],
                                         "bias": 0.0, "threshold": 0.4})
    module = repo / "data" / "net.pt"
    module.write_bytes(b"module bytes")
    sha = hashlib.sha256(b"module bytes").hexdigest()
    write(repo / "data" / "net.pt.io.json", {"schema": "trech_torchscript_io_v1", "model_sha256": sha,
                                             "input_features": ["t"], "output_features": ["y"],
                                             "trained_scale_bands": ["micro"],
                                             "holdout": {"r2_min": 0.97, "samples": 40}})
    (repo / "data" / "stale.pt").write_bytes(b"other bytes")
    write(repo / "data" / "stale.pt.io.json", {"schema": "trech_torchscript_io_v1", "model_sha256": sha,
                                               "input_features": ["t"], "output_features": ["y"]})
    write(repo / "data" / "orphan.pt.io.json", {"schema": "trech_torchscript_io_v1", "model_sha256": sha,
                                                "input_features": ["t"], "output_features": ["y"]})
    # A module with an evolved twin is listed once, through the twin.
    (repo / "data" / "evo.pt").write_bytes(b"evolved")
    write(repo / "data" / "evo.arch.json", {"schema": "trech_evolved_arch_v1", "input_features": ["a"],
                                            "output_features": ["b"], "trained_from": {"parameter_count": 3}})
    write(repo / "data" / "evo.pt.io.json", {"schema": "trech_torchscript_io_v1", "input_features": ["a"],
                                             "output_features": ["b"]})
    scan = scan_models(repo, None)
    by_name = {e.name: e for e in scan.entries}
    assert set(by_name) == {"ridge.json", "strat.json", "net.pt", "stale.pt", "orphan.pt", "evo.pt"}
    ridge, strat, net = by_name["ridge.json"], by_name["strat.json"], by_name["net.pt"]
    assert ridge.format == "ridge" and ridge.inputs == ["H", "O", "density_gcm3"] and ridge.parameters == 4
    assert ridge.outputs == ["refractive_index"] and "engine loader assigns" in entry_html(ridge)
    assert strat.format == "logistic" and strat.inputs == ["edep", "steps"] and strat.outputs == ["p_exceptional"]
    assert net.format == "torchscript" and net.path == module and net.descriptor == repo / "data" / "net.pt.io.json"
    assert net.bands == ["micro"] and net.holdout_r2 == 0.97 and not net.error and net.sha256 == sha
    assert net.readable_path.name == "net.pt.io.json" and "Described by" in entry_html(net, repo)
    assert "does not match this module" in by_name["stale.pt"].error
    assert "not in this folder" in by_name["orphan.pt"].error
    assert by_name["evo.pt"].schema == "trech_evolved_arch_v1"


def test_browser_reveal_and_open_actions(tmp_path):
    repo = tmp_path / "repo"
    module = repo / "data" / "net.pt"
    module.parent.mkdir(parents=True)
    module.write_bytes(b"m")
    write(repo / "data" / "net.pt.io.json", {"schema": "trech_torchscript_io_v1", "input_features": ["t"],
                                             "output_features": ["y"]})
    opened, revealed = [], []
    browser = ModelBrowser(repo, None, settings=QSettings(str(tmp_path / "s.ini"), QSettings.IniFormat),
                           pick_folder=lambda: None, open_file=lambda p: opened.append(p) or True,
                           reveal_file=lambda p: revealed.append(p) or True)
    assert not browser.open_button.isEnabled() and not browser.open_selected()
    assert browser.select(module)
    assert browser.open_button.isEnabled() and browser.reveal_button.isEnabled()
    browser.open_button.click()
    browser.reveal_button.click()
    assert opened == [repo / "data" / "net.pt.io.json"]  # the binary module's readable descriptor
    assert revealed == [module]


def test_bare_torchscript_modules_are_listed_as_positional_only(tmp_path):
    """2026-12-02: a `.pt` with neither sidecar nor twin is listed, positional-only."""
    import zipfile

    repo = tmp_path / "repo"
    data = repo / "data"
    data.mkdir(parents=True)
    with zipfile.ZipFile(data / "bare.pt", "w") as archive:   # TorchScript: compiled code inside
        archive.writestr("bare/code/__torch__.py", "def forward(self, x): return x\n")
        archive.writestr("bare/data.pkl", b"\x80\x02.")
    with zipfile.ZipFile(data / "weights.pt", "w") as archive:  # torch.save checkpoint: no code
        archive.writestr("weights/data.pkl", b"\x80\x02.")
    (data / "junk.pt").write_bytes(b"not a zip")
    scan = scan_models(repo, None)
    by_name = {e.name: e for e in scan.entries}
    assert set(by_name) == {"bare.pt"}
    bare = by_name["bare.pt"]
    assert bare.format == "torchscript" and bare.names_from == "positional" and not bare.error
    assert bare.sha256 == hashlib.sha256((data / "bare.pt").read_bytes()).hexdigest()
    assert not bare.has_text
    html_text = entry_html(bare, repo)
    assert "positional" in html_text and "sidecar" in html_text
    # A bare module cannot be opened as text; it can still be revealed.
    opened, revealed = [], []
    browser = ModelBrowser(repo, None, settings=QSettings(str(tmp_path / "s.ini"), QSettings.IniFormat),
                           pick_folder=lambda: None, open_file=lambda p: opened.append(p) or True,
                           reveal_file=lambda p: revealed.append(p) or True)
    assert browser.select(data / "bare.pt")
    assert not browser.open_button.isEnabled() and not browser.open_selected()
    assert browser.reveal_selected() and revealed == [data / "bare.pt"] and opened == []
    # Adding a sidecar makes the sidecar entry describe it instead.
    write(data / "bare.pt.io.json", {"schema": "trech_torchscript_io_v1", "input_features": ["t"],
                                     "output_features": ["y"]})
    named = {e.name: e for e in scan_models(repo, None).entries}["bare.pt"]
    assert named.names_from == "file" and named.descriptor == data / "bare.pt.io.json"


def test_browser_opens_files_in_studios_read_only_viewer(tmp_path):
    """2026-12-04: Open in viewer shows the file inside Studio, read-only; the system app is a button."""
    from trech_studio.ui import file_viewer

    repo = tmp_path / "repo"
    model = repo / "data" / "m.json"
    model.parent.mkdir(parents=True)
    raw = json.dumps({"model": "generic_surrogate_v1", "input_features": ["t"], "output_features": ["y"],
                      "input_mean": [0], "input_std": [1], "output_mean": [0], "output_std": [1],
                      "layers": [{"weights": [[0.5]], "bias": [0], "activation": "none"}]})
    model.write_text(raw)
    browser = ModelBrowser(repo, None, settings=QSettings(str(tmp_path / "s.ini"), QSettings.IniFormat),
                           pick_folder=lambda: None, reveal_file=lambda p: True)
    assert browser.select(model) and browser.open_button.text() == "Open in viewer"
    assert browser.open_selected()
    viewer = browser.viewer
    assert viewer is not None and viewer.path == model and viewer.text.isReadOnly()
    assert '"input_features": [' in viewer.text.toPlainText(), "single-line JSON is indented for reading"
    assert "file is unchanged" in viewer.note.text() and model.read_text() == raw
    assert viewer.find("output_std") and viewer.text.textCursor().selectedText() == "output_std"
    assert viewer.find("input_features"), "find wraps to the top"
    assert not viewer.find("no such text")
    external = []
    viewer._open_external = lambda p: external.append(p) or True
    viewer.external_button.click()
    assert external == [model]
    # The same viewer is reused; a large file shows its head only.
    big = repo / "data" / "big.txt"
    big.write_text("x" * 100 + "\n" + "y" * 100)
    text, note = file_viewer.readable_text(big, max_bytes=50)
    assert text == "x" * 50 and "shown" in note
    assert viewer.show_file(big) and browser.viewer is viewer
    assert not viewer.show_file(repo / "missing.json") and "cannot read" in viewer.note.text()
