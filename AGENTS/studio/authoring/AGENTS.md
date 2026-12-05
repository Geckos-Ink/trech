# Scenario and process editing — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

**Scenario bundles:** `examples/scenarios/<name>/` holds physics plus `.view.js`,
`.validation.js` and `.ui.js`. The C++ loader inventories all companions; the source editor can
edit/save/re-inspect them while Run stays bound to the root. Built-in Chemistry/atomic-reference actions resolve the bundled physics entry points.
Browser discovery hides companions
and shared `trech_*.js` modules. Typed parameter factories work identically outside Studio.
Contract: [`docs/scenarios/scenario_bundles.md`](../../../docs/scenarios/scenario_bundles.md).

**Completion catalog:** `code_editor.py` `_MEMBERS`/`_CONFIG_MEMBERS` mirror the executable
surface only: `ctx.step` lists the engine step detail and `ctx.runtime.runId`, `TRECH_GEOMETRY`
its generator/audit functions, and `environment`/`medium` share the `detector` member list
(`studio/tests/test_code_completion.py`).

**JS process authoring:** `studio/trech_studio/ui/code_editor.py` switches between engine-inventoried included
sources, retains drafts and keeps Run bound to the root scenario. Ignored config keys
(2026-12-02): the main window passes `inspection.unknown_keys` to `CodeEditor.set_unknown_keys`;
`find_config_key` (lexical: last path name as an object key outside comments, nearest preceding
parent name wins, indices dropped) locates each in the visible source then the other sources;
the visible line gets an `ExtraSelection`, and `unknown_keys_label` links each key to its
file:line (`_jump_to_key`) or says it is not written by name. Tests: `test_code_completion.py`. Save rejects external edits
and re-inspects typed declarations plus `TRECH_STUDIO` without restarting; already-running
workers are unchanged. `CodeEditor.dirty_paths()` includes visible and dormant root/include drafts;
source names show `*`. Scenario replacement and close offer Save/Discard/Cancel with Cancel as
default. Cancellation/failed Save precedes playback clearing or job shutdown, including browser
and Chemistry switch paths. This protects JS sources; typed-option/Chemistry persistence, crash
recovery and atomic multi-file disk writes remain roadmap work.
`studio/trech_studio/engine/parameters.py` validates the data-only `trech_studio_v1` descriptor;
`studio/trech_studio/ui/processes.py` displays declared process roles and configured models, never starts training.
It also selects recorded material streams. Material comparison streams may declare step-index
clocks and hide unrelated Geant4 probe geometry via `show_geant4_scene:false`, reported in capture
metadata. Full contract: [`docs/studio/studio_authoring.md`](../../../docs/studio/studio_authoring.md).

**Transport-scene export:** `studio/trech_studio/scene/writer.py` exposes pure
`scene_to_config` / `scene_to_js`. Loaded scenes require the full provenance config;
unchanged canonical fields remain intact, including source origin/spread, isotope/element
composition, unused materials, physics options and an independent primary beam. Only authored
model edits are overlaid; derived optics/appearance never become physics inputs. The writer
checks geometry/source and run identity against the recorded snapshot, rejecting callbacks,
unsupported edited shapes, nonfinite values and JS values that cannot round-trip. Volumes are
emitted parents-first by a stable order (`_order_volumes`); unknown parents, cycles and recorded
configs that relied on the engine's world fallback (`_check_recorded_hierarchy`) are refused.
**Dependency packaging:** `scene/dependencies.py` (`recorded_dependencies`, `locate_dependency`,
`package_dependencies`, `run_search_dirs`) and `writer.scene_to_bundle` tie every
`models[].path` / optics surrogate / stratifier path to the run's `model_artifacts` SHA-256
(plus `io_sidecar_sha256` for TorchScript sidecars), copy verified files to
`<export>_deps/` and repoint the config; anything without a recorded loaded digest is refused.
`ui/main_window._scene_bundle` drives both Inspector export-ability and the File action, which
never overwrites a different existing dependency file. The engine resolves these relative
paths beside the scenario (`trech::resolveArtifactPath`). Tests: `studio/tests/test_scene_dependencies.py`
(includes a real-engine export rerun from an unrelated working directory).
Named beams retain their source fields across reorder/nonprimary deletion; primary deletion,
identity changes and edits among multiple unnamed sources require the original scenario.
`File → Export scene scenario…` saves a separate transport draft without changing the open
source workspace or workers; it refuses to overwrite inventoried sources or retained drafts.
**Transport Inspector drafts:** `ui/inspector.py` exposes world size/material, primitive
box/sphere/tube/cylinder dimensions, volume pose/material and single or named beam particle/energy,
direction, origin, disk spot radius, divergence cone half-angle and fractional energy sigma.
Source controls read the full recorded config; optional `Beam` draft overrides retain source
facts omitted by the viz schema. Unchanged source defaults stay omitted, and edits overlay only
changed beam fields so untouched energy, spectrum and polarization remain exact. Directions must
be finite/nonzero, spreads finite/nonnegative, and divergence at most 180 degrees.
The World inspector adds boxes, spheres, tubes and cylinders through the same volume fields
used for edits; the `scene_parent` control nests a new volume (default world) or reparents an
existing one, offering only parents that cannot form a cycle. Pose is relative to the parent.
`SceneModel.world_placements()` composes a volume with a parent declared earlier (unknown, later
and built-in parents place it in the world, matching `resolveParentVolume`); the renderer's model
matrices and `bounds_mm` use it. Rotations are `(Rz·Ry·Rx)ᵀ` (`euler_matrix`), the sense
`G4PVPlacement` gives the engine's frame rotation, confirmed by
`tests/fixtures/rotation_sense/rotation_sense_probe.js`; keep `tools/viz` and
`js/trech_geometry.js` (overlap bounds) on the same rule. The volume inspector removes a leaf volume from the draft.
The writer rejects case-insensitive name collisions, new names reserved for built-in parents,
and removal of a parent still referenced by a child.
**Custom materials:** `scene/materials.py` holds the Inspector's one-per-line component text
(`format_components`/`parse_components`: `element|material <name>` + `fraction <x>` or
`atoms <n>`, optional `A <massNumber>`), `validate_material` (the engine's
`buildCustomMaterials` rules: positive density, at least one component, element symbols Z 1–118
with A ≥ Z, all-or-none stoichiometric elements, material components `G4_*` or an earlier custom
material, no `G4_` prefix for new names) and `material_references`. `MaterialDef.authored` is
false for derived-optics aliases, which stay read-only. The writer validates each new or changed
material on the written entry (unchanged fields keep the recorded config), keeps new entries
minimal (no empty `smiles`) and refuses removing a recorded material still used by the world,
medium, a volume or another material. The Inspector seeds component text from the recorded config
when its `{material, fraction}` projection matches the scene, because viz scenes before
2026-11-26 dropped `element`/`atoms`/`massNumber` (`RunAction` now emits them); untouched text
keeps the model's components so a no-op Apply stays a no-op. Tests: `studio/tests/test_scene_materials.py`
(includes a strict `trech inspect` round-trip of nested custom materials).
**Per-field engine diagnostics:** `run_summary.engine_field_diagnostics(result)` returns
`{(kind, name): {field: [lines]}}` from the run's `geometry_resolution` issues and
`config_unknown_keys` (field keys `material`, `parent`, `shape`, `position`, `world_material`,
`medium`, `unknown:<key>`); `geometry_resolution_marks` uses the same parser
(`_resolution_issues`), so Outliner marks and Inspector rows stay identical.
`Inspector.set_field_diagnostics` is set on run load and cleared on `_apply_scene`; drafts keep the
recorded run's diagnostics, labelled as such. Tests: `studio/tests/test_inspector_diagnostics.py`.
Apply builds a detached candidate, validates it through the same lossless writer, and only then
updates the scene/Outliner/viewport. Each applied draft is recorded in `scene/history.SceneHistory`
(pure data, deep-copied before/after snapshots with their selections, 100-edit limit); **Edit ▸
Undo/Redo scene edit** (`StudioWindow.undo_scene_edit`/`redo_scene_edit`) reinstall a snapshot
through `_install_scene_draft`, the same path Apply uses. `_scene_dirty` compares with
`_scene_saved` (the loaded scene or the last export), so undoing back to it leaves nothing to save.
`_apply_scene` clears the history. Callback/model-bearing or mismatched runs remain read-only.
Recorded playback and precision are hidden for the draft; original config/score/emit reports retain
their recorded meaning. Applying leaves JS source drafts and active jobs untouched. Export saves a
separate JS file; Run still targets the open source. Unsaved scene replacement/close offers
Save(export)/Discard/Cancel, with Cancel as default; failed/cancelled export preserves the draft.
Discard restores recorded geometry; reload the run to restore its playback. Draft preview capture
is disabled until its exported scenario is run. Opening an output directory without a viz scene
is refused before replacing any scene/results, preserving their pairing. Gizmos, companions and typed
declarations are not reconstructed.

**Live lab editing (2026-12-05):** when the loaded output is the active live lab's
(`_live_output_loaded`), `_configure_scene_editing` enables the Inspector without the export
bundle check, and `_apply_scene_edit` hands the candidate to `_apply_live_scene_edit`:
`scene.writer.live_config_patch(scene, recorded_config)` returns the changed top-level config
sections whole (a merge patch replaces arrays) and `None` for removed ones, writing the scene with
`allow_callbacks=True` because the hooks stay with the running scenario. The patch goes to
`LiveScenarioLab.patch`, and the candidate shows as a draft (not recorded in scene history: live
edits have no undo). Each batch with a scene starts the 250 ms `_live_refresh` timer;
`_refresh_live_view` calls `open_output_dir(out, live=True)` (no draft prompt, no bundle grading)
and restores the selection. A different open draft is kept, with one console note. The lab
starts with `--viz-all --viz-max-trajectories <render budget>`. A status-bar `QLabel`
(`liveLabStatus`) shows `describe_status`, and **Run ▸ Live lab: run continuously** toggles
`set_continuous`. Tests: `studio/tests/test_live_lab.py` (controller and the real-engine window
loop), `studio/tests/test_scene_writer.py` (`live_config_patch`).
Tests: `studio/tests/test_scene_editing.py` (atomic Apply validation, draft/recorded isolation,
source/job preservation, scene-draft guard and undo/redo with real key events),
`studio/tests/test_scene_history.py` (pure history) and `studio/tests/test_scene_writer.py` (exact unchanged config + edit isolation through real
`trech inspect`, canonical source/material preservation, lossy-export guards and File export).
