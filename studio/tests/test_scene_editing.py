"""Inspector drafts are validated, exportable, and never inherit recorded playback."""
from copy import deepcopy
import json
import os
from pathlib import Path
import sys
from unittest.mock import patch

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PySide6.QtWidgets import QApplication, QPushButton, QWidget
from trech_studio.engine.outputs import RunResult
from trech_studio.scene.writer import scene_to_config
from trech_studio.settings import StudioSettings
from trech_studio.ui import main_window as module
from test_scene_writer import recorded_scene

_APP = QApplication.instance() or QApplication([])


class DraftViewport(QWidget):
    def __init__(self):
        super().__init__()
        self.scene = None
        self.playback = None

    def set_scene(self, value): self.scene = value
    def set_playback(self, value): self.playback = value
    def set_playback_time(self, value): pass
    def set_render_budget(self, value): pass


@pytest.fixture
def window(tmp_path):
    scene, config = recorded_scene()
    scene.source_path = str(tmp_path / "trech_viz_scene.json")
    repo = Path(__file__).resolve().parents[2]
    with patch.object(module, "create_viewport", lambda **kwargs: DraftViewport()):
        window = module.StudioWindow(StudioSettings(repo_root=repo, engine_bin=repo / "build/rel/trech"))
    window._loaded_run = RunResult(tmp_path, provenance=[{"config_json": json.dumps(config)}],
                                   viz_scene_path=Path(scene.source_path))
    window._apply_scene(scene)
    window._configure_scene_editing()
    source = tmp_path / "source.js"
    source.write_text("// original source")
    window.code_editor.load_file(source)
    window.code_editor.editor.setPlainText("// independent source draft")
    window.test_original_config = deepcopy(config)
    yield window
    # Tests leave their intentionally unsaved drafts intact, so avoid the close guard at teardown.
    window.deleteLater()
    _APP.processEvents()


def apply(panel):
    panel.findChild(QPushButton, "apply_scene_draft").click()


def test_add_and_remove_primitives_in_the_exportable_draft(window):
    panel = window.inspector
    panel.show_node("world", "")
    panel.findChild(QPushButton, "add_scene_volume").click()
    panel._fields["name"].setText("SAMPLE")
    apply(panel)
    assert "unique" in panel._edit_status.text()
    assert not window._scene_dirty

    panel._fields["name"].setText("Target")
    panel._fields["shape"].setCurrentText("sphere")
    panel._fields["outer_radius"].setText("2")
    panel._fields["position"].setText("25, 0, 0")
    apply(panel)
    assert window._scene_dirty
    assert window.outliner.selectedItems()[0].text(0) == "Target"
    assert window.viewport.scene is window._scene
    panel.show_node("volume", "sample")
    panel.findChild(QPushButton, "remove_scene_volume").click()
    assert "world" in window.outliner.selectedItems()[0].text(0)
    assert window.code_editor.text() == "// independent source draft"
    expected = deepcopy(window.test_original_config)
    expected["geometry"]["volumes"] = [{
        "name": "Target", "material": "G4_AIR", "scoreEdep": False, "tags": [],
        "shape": {"type": "sphere", "outerRadiusMm": 2., "innerRadiusMm": 0.},
        "placement": {"parent": "world", "positionMm": [25., 0., 0.], "rotationDeg": [0., 0., 0.]},
    }]
    assert scene_to_config(window._scene, window._loaded_run.recorded_config()) == expected


def test_inspector_edits_world_volume_shape_pose_and_beam_without_mutating_recorded_config(window):
    panel = window.inspector
    panel.show_node("world", "")
    panel._fields["world_size"].setText("150")
    apply(panel)
    assert window._scene.world_size_mm == 150

    panel.show_node("volume", "sample")
    panel._fields["shape"].setCurrentText("tube")
    assert not panel._fields["size"].isEnabled() and panel._fields["length"].isEnabled()
    panel._fields["outer_radius"].setText("12")
    panel._fields["inner_radius"].setText("8")
    panel._fields["length"].setText("30")
    panel._fields["position"].setText("2, 3, 4")
    panel._fields["rotation"].setText("10, 20, 30")
    panel._fields["material"].setCurrentText("G4_AIR")
    apply(panel)
    vol = window._scene.volumes[0]
    assert vol.shape.type == "tube" and vol.shape.size_mm == (0., 0., 0.)
    assert vol.position_mm == (2., 3., 4.) and vol.rotation_deg == (10., 20., 30.)
    assert vol.material == "G4_AIR"
    assert window.outliner.selectedItems()[0].text(1) == "tube"
    assert window.viewport.scene is window._scene

    panel.show_node("beam", "gamma")
    panel._fields["particle"].setText("proton")
    panel._fields["energy"].setText("2e7")
    apply(panel)
    assert window._scene.beams[0].particle == "proton"
    assert window._scene.beams[0].energy_ev == 2e7
    assert window.outliner.selectedItems()[0].text(0) == "proton"
    original = window._loaded_run.recorded_config()
    assert original == window.test_original_config
    edited = scene_to_config(window._scene, original)
    assert edited["beam"]["originMm"] == original["beam"]["originMm"]
    assert edited["beam"]["energyMeV"] == 20.
    assert edited["materials"] == original["materials"]
    assert window._scene.raw["world"]["size_mm"] == 100.
    assert window.code_editor.text() == "// independent source draft"
    assert window.code_editor.current_path().read_text() == "// original source"


def test_beam_source_fields_use_recorded_values_and_preserve_exact_untouched_energy(window):
    panel = window.inspector
    panel.show_node("beam", "gamma")
    assert panel._fields["origin"].text() == "1.0, 2.0, -30.0"
    assert float(panel._fields["spot_radius_mm"].text()) == 2.
    assert float(panel._fields["divergence_deg"].text()) == 3.
    assert float(panel._fields["energy_spread_fractional"].text()) == .05
    apply(panel)
    assert not window._scene_dirty  # Viewing/applying must not author implicit overrides.
    panel._fields["direction"].setText("1, 0, 2")
    panel._fields["origin"].setText("4, 5, -20")
    panel._fields["spot_radius_mm"].setText("0")
    panel._fields["divergence_deg"].setText("12")
    panel._fields["energy_spread_fractional"].setText("0.1")
    apply(panel)
    expected = deepcopy(window.test_original_config)
    expected["beam"].update(direction=[1., 0., 2.], originMm=[4., 5., -20.],
                            spotRadiusMm=0., divergenceDeg=12., energySpreadFractional=.1)
    assert scene_to_config(window._scene, window._loaded_run.recorded_config()) == expected
    assert window._scene_dirty and window._scene_is_draft
    assert window._loaded_run.recorded_config() == window.test_original_config
    panel.show_node("world", "")
    panel.show_node("beam", "gamma")
    assert panel._fields["origin"].text() == "4.0, 5.0, -20.0"
    assert float(panel._fields["spot_radius_mm"].text()) == 0.
    # Reverting source fields retains the exact original values and omissions.
    panel._fields["direction"].setText("0, 0, 1")
    panel._fields["origin"].setText("1, 2, -30")
    panel._fields["spot_radius_mm"].setText("2")
    panel._fields["divergence_deg"].setText("3")
    panel._fields["energy_spread_fractional"].setText("0.05")
    apply(panel)
    assert scene_to_config(window._scene, window.test_original_config) == window.test_original_config


@pytest.mark.parametrize("key,value", [("direction", "0,0,0"), ("direction", "0,nan,1"),
                                      ("origin", "1,2"), ("origin", "0,0,inf"),
                                      ("spot_radius_mm", "-1"), ("spot_radius_mm", "nan"),
                                      ("divergence_deg", "-1"), ("divergence_deg", "181"),
                                      ("energy_spread_fractional", "-0.1"), ("energy", "0")])
def test_invalid_beam_source_edits_are_atomic(window, key, value):
    panel = window.inspector
    panel.show_node("beam", "gamma")
    panel._fields[key].setText(value)
    original = deepcopy(window._scene)
    apply(panel)
    assert window._scene == original and not window._scene_dirty
    assert panel._edit_status.text()


@pytest.mark.parametrize("key,value", [("outer_radius", "-1"), ("inner_radius", "12"),
                                       ("position", "1,2"), ("rotation", "0,nan,0")])
def test_invalid_edits_are_atomic_and_keep_the_current_scene(window, key, value):
    panel = window.inspector
    panel.show_node("volume", "sample")
    panel._fields["shape"].setCurrentText("tube")
    panel._fields["outer_radius"].setText("12")
    panel._fields["inner_radius"].setText("8")
    panel._fields["length"].setText("30")
    panel._fields[key].setText(value)
    original = deepcopy(window._scene)
    apply(panel)
    assert window._scene == original and not window._scene_dirty
    assert panel._edit_status.text()


def test_apply_hides_recorded_playback_and_does_not_touch_sources_or_active_jobs(window):
    stopped = []
    window._runner.stop = lambda: stopped.append("runner")
    window._preview_export.stop = lambda: stopped.append("preview")
    window._quantum_job.stop = lambda: stopped.append("reference")
    window.viewport.playback = object()
    window.inspector.show_node("world", "")
    window.inspector._fields["world_size"].setText("200")
    apply(window.inspector)
    assert window.viewport.playback is None and window.timeline._playback is None
    assert window._scene_is_draft and window._scene_dirty and window._loaded_run is not None
    assert not stopped and window.code_editor.text() == "// independent source draft"
    with patch.object(module.QFileDialog, "getExistingDirectory") as dialog:
        window._export_preview(False)
        dialog.assert_not_called()
    # Changing the stream selector cannot put old trajectories back over the new geometry.
    window._select_recorded_stream(0)
    assert window.viewport.playback is None


def test_scene_guard_cancel_and_failed_export_preserve_scene_and_jobs(window, tmp_path):
    from PySide6.QtGui import QCloseEvent
    from PySide6.QtWidgets import QMessageBox
    window.inspector.show_node("world", "")
    window.inspector._fields["world_size"].setText("200")
    apply(window.inspector)
    scene = window._scene
    with patch.object(QMessageBox, "exec", return_value=QMessageBox.Cancel):
        window.open_output_dir(tmp_path / "other")
        assert not window.open_scenario(tmp_path / "other.js")
        event = QCloseEvent()
        window.closeEvent(event)
        assert not event.isAccepted()
    with patch.object(QMessageBox, "exec", return_value=QMessageBox.Save), \
            patch.object(module.QFileDialog, "getSaveFileName", return_value=("", "")):
        assert not window._resolve_scene_draft()
    assert window._scene is scene and window._scene_dirty
    target = tmp_path / "scene.js"
    with patch.object(module.QFileDialog, "getSaveFileName", return_value=(str(target), "")):
        assert window._export_scene_scenario()
    assert not window._scene_dirty and window._scene_is_draft and target.is_file()
    assert window.code_editor.text() == "// independent source draft"


def test_callback_runs_keep_the_inspector_read_only(window):
    config = window._loaded_run.recorded_config()
    config["hooks"] = {"registered": ["onRun"]}
    window._loaded_run.provenance = [{"config_json": json.dumps(config)}]
    window._configure_scene_editing()
    window.inspector.show_node("world", "")
    assert not window.inspector._fields
    assert "callbacks" in window.inspector._editing_reason


def test_noop_apply_and_explicit_discard_do_not_leave_an_unsaved_scene(window):
    from PySide6.QtWidgets import QMessageBox
    window.inspector.show_node("world", "")
    apply(window.inspector)
    assert not window._scene_dirty and "No scene fields changed" in window.inspector._edit_status.text()
    window.inspector._fields["world_size"].setText("200")
    apply(window.inspector)
    with patch.object(QMessageBox, "exec", return_value=QMessageBox.Discard):
        assert window._resolve_scene_draft()
    assert window._scene.world_size_mm == 100. and not window._scene_dirty and not window._scene_is_draft
    assert window.viewport.scene is window._scene and window._resolve_scene_draft()
    assert window.code_editor.text() == "// independent source draft"


@pytest.mark.parametrize("draft", [False, True])
def test_sceneless_output_cannot_mix_new_results_with_previous_scene(window, tmp_path, draft):
    if draft:
        window.inspector.show_node("world", "")
        window.inspector._fields["world_size"].setText("200")
        apply(window.inspector)
        with patch.object(module.QFileDialog, "getSaveFileName", return_value=(str(tmp_path / "scene.js"), "")):
            assert window._export_scene_scenario()
        assert not window._scene_dirty and window._scene_is_draft
    scene, result = window._scene, window._loaded_run
    old_playback = window.viewport.playback
    missing = tmp_path / "no_scene"
    missing.mkdir()
    (missing / "trech_scores.jsonl").write_text('{"n_events": 999}\n')
    window.open_output_dir(missing)
    assert window._scene is scene and window._loaded_run is result
    assert window.viewport.playback is old_playback and window._scene_is_draft == draft


def test_outliner_marks_engine_geometry_substitutions(window, tmp_path):
    from trech_studio.run_summary import geometry_resolution_marks
    from trech_studio.ui.outliner import RESOLUTION_MARK

    block = {"schema": "trech_geometry_resolution_v1", "material_fallback_count": 1,
             "parent_fallback_count": 1, "volume_skipped_count": 1, "issues": [
                 {"kind": "parent_fallback", "role": "volume", "volume": "sample",
                  "requested": "ghost", "resolved": "world", "reason": "unknown_parent"},
                 {"kind": "material_fallback", "role": "world", "volume": "",
                  "requested": "air", "resolved": "G4_AIR", "reason": "unknown_material"},
                 {"kind": "volume_skipped", "role": "volume", "volume": "not_declared",
                  "requested": "cone", "resolved": "", "reason": "invalid_shape"}]}
    # Older runs (no block) produce no marks; run_end wins over run_start.
    assert geometry_resolution_marks(RunResult(tmp_path, provenance=[{"phase": "run_start"}])) == {}
    result = RunResult(tmp_path, provenance=[{"phase": "run_start", "geometry_resolution": block},
                                             {"phase": "run_end", "geometry_resolution": block}])
    marks = geometry_resolution_marks(result)
    assert marks[("volume", "sample")] == ["placed in the world, not in 'ghost' (unknown_parent)"]
    assert marks[("world", "")] == ["material 'air' → G4_AIR (unknown_material)"]
    assert marks[("volume", "not_declared")] == ["not built by the engine (invalid_shape)"]

    overlap = {"schema": "trech_geometry_resolution_v1", "overlap_count": 2, "issues": [
        {"kind": "overlap", "role": "volume", "volume": "a", "requested": "b", "resolved": "",
         "reason": "overlaps_sibling", "depth_mm": 1.5},
        {"kind": "overlap", "role": "volume", "volume": "c", "requested": "World",
         "resolved": "", "reason": "protrudes_parent", "depth_mm": 2.0}]}
    overlap_marks = geometry_resolution_marks(
        RunResult(tmp_path, provenance=[{"phase": "run_end", "geometry_resolution": overlap}]))
    # A sibling overlap marks both volumes; a protrusion marks only the protruding one.
    assert overlap_marks[("volume", "a")] == ["overlaps 'b' by ≥ 1.5 mm (overlap)"]
    assert overlap_marks[("volume", "b")] == ["overlaps 'a' by ≥ 1.5 mm (overlap)"]
    assert overlap_marks[("volume", "c")] == ["protrudes from 'World' by ≥ 2 mm (overlap)"]
    assert ("volume", "World") not in overlap_marks

    outliner = window.outliner
    # Only nodes present in the declared tree are marked; marking twice does not stack labels.
    assert outliner.set_resolution_marks(marks) == 2
    assert outliner.set_resolution_marks(marks) == 2
    labels = {}

    def visit(item):
        labels[item.data(0, 0x0100)] = item
        for i in range(item.childCount()):
            visit(item.child(i))
    for i in range(outliner.topLevelItemCount()):
        visit(outliner.topLevelItem(i))
    sample = labels[("volume", "sample")]
    assert sample.text(0).count(RESOLUTION_MARK) == 1
    assert "engine: placed in the world" in sample.toolTip(0)
    assert labels[("world", "")].text(0).endswith(RESOLUTION_MARK)
    assert sample.toolTip(0).count("engine:") == 1
    unmarked = [item for key, item in labels.items()
                if isinstance(key, tuple) and key not in marks]
    assert unmarked and all(RESOLUTION_MARK not in item.text(0) for item in unmarked)
    # A new scene clears the marks: the tree shows the declared scene again.
    window._apply_scene(window._scene)
    assert outliner.resolution_marks() == {}
    assert RESOLUTION_MARK not in outliner.topLevelItem(0).text(0)


def test_undo_and_redo_restore_drafts_selection_and_saved_state(window):
    panel = window.inspector
    assert not window._undo_scene_action.isEnabled()
    recorded = deepcopy(window._scene)
    panel.show_node("world", "")
    panel._fields["world_size"].setText("150")
    apply(panel)
    panel.show_node("beam", "gamma")
    panel._fields["particle"].setText("proton")
    apply(panel)
    assert window._undo_scene_action.isEnabled() and "beam proton" in window._undo_scene_action.text()

    # Undo the beam edit: the renamed unnamed beam is selected again by its old particle label.
    assert window.undo_scene_edit()
    assert window._scene.beams[0].particle == "gamma" and window._scene.world_size_mm == 150
    assert window.outliner.selectedItems()[0].text(0) == "gamma"
    assert window._scene_dirty and window.viewport.scene is window._scene
    assert window._redo_scene_action.isEnabled()

    # Undo back to the recorded geometry: still a draft (playback stays hidden) but nothing to save.
    assert window.undo_scene_edit() and not window.undo_scene_edit()
    assert window._scene == recorded and not window._scene_dirty and window._scene_is_draft
    assert window.viewport.playback is None

    assert window.redo_scene_edit() and window.redo_scene_edit() and not window.redo_scene_edit()
    assert window._scene.beams[0].particle == "proton" and window._scene_dirty
    assert window._loaded_run.recorded_config() == window.test_original_config
    assert window.code_editor.text() == "// independent source draft"


def test_undo_of_an_added_volume_selects_the_world_and_new_edits_drop_redo(window):
    panel = window.inspector
    panel.show_node("world", "")
    panel.findChild(QPushButton, "add_scene_volume").click()
    panel._fields["name"].setText("Target")
    apply(panel)
    assert window._scene.volume_by_name("Target") is not None
    assert window.undo_scene_edit()
    assert window._scene.volume_by_name("Target") is None
    assert window.outliner.selectedItems()[0].text(0).lower().startswith("world")
    panel.show_node("world", "")
    panel._fields["world_size"].setText("180")
    apply(panel)
    assert not window._redo_scene_action.isEnabled() and not window.redo_scene_edit()


def test_loading_a_scene_clears_history_and_export_marks_the_saved_state(window, tmp_path):
    panel = window.inspector
    panel.show_node("world", "")
    panel._fields["world_size"].setText("150")
    apply(panel)
    target = tmp_path / "scene.js"
    with patch.object(module.QFileDialog, "getSaveFileName", return_value=(str(target), "")):
        assert window._export_scene_scenario()
    assert not window._scene_dirty
    assert window.undo_scene_edit() and window._scene_dirty
    assert window.redo_scene_edit() and not window._scene_dirty

    window._apply_scene(deepcopy(window._scene))
    assert not window._undo_scene_action.isEnabled() and not window.undo_scene_edit()


def test_scene_undo_shortcut_leaves_focused_text_fields_their_own_undo(window):
    from PySide6.QtGui import QKeySequence
    from PySide6.QtTest import QTest
    panel = window.inspector
    panel.show_node("world", "")
    panel._fields["world_size"].setText("150")
    apply(panel)
    window.show()
    window.activateWindow()
    _APP.processEvents()
    field = panel._fields["world_size"]
    field.setFocus()
    field.selectAll()
    QTest.keyClicks(field, "77")
    QTest.keySequence(field, QKeySequence.Undo)
    _APP.processEvents()
    # The focused field undid its own typing; the scene draft is untouched.
    assert field.text() == "150.0" and window._scene.world_size_mm == 150
    window.outliner.setFocus()
    QTest.keySequence(window.outliner, QKeySequence.Undo)
    _APP.processEvents()
    assert window._scene.world_size_mm == 100 and not window._scene_dirty
    window.hide()


def test_a_trace_emit_link_also_moves_the_timeline_to_a_playing_frame(window):
    jumps, logs = [], []
    window._jump_to_emit_time = jumps.append
    window.console.log_info = logs.append
    with patch.object(window.emit_inspector, "select_emit", return_value=True), \
            patch.object(window.emit_inspector, "selected_timeline_time", return_value=1.5):
        window._show_trace_emits("onEventEnd", 2)
    with patch.object(window.emit_inspector, "select_emit", return_value=True), \
            patch.object(window.emit_inspector, "selected_timeline_time", return_value=None):
        window._show_trace_emits("onRunEnd", -1)
    assert jumps == [1.5]
    with patch.object(window.emit_inspector, "select_emit", return_value=False):
        window._show_trace_emits("onRunEnd", -1)
    assert logs[-1] == "trace: onRunEnd wrote no emit outside events of the loaded run"
