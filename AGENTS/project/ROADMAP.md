# Project workflow and shared status — roadmap

[Root principles](../../AGENTS.md) · [Root roadmap](../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

## Choose a subcategory

| Scope | Context | Work remaining |
| --- | --- | --- |
| Completed project milestones | [AGENTS.md](history/AGENTS.md) | [ROADMAP.md](history/ROADMAP.md) |
| Sputnik north star | [AGENTS.md](north-star/AGENTS.md) | [ROADMAP.md](north-star/ROADMAP.md) |

Dated records apply to their captured checkout. Current contracts, code and tests take precedence; these results do not validate later changes.

Shared priorities and structure belong here; component checklists live in the [roadmap index](../../ROADMAP.md).

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../ROADMAP.md#priority-keys) ·
[implementation route](../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P2** · R5 · Geometry authoring: GDML import, boolean/union solids and Studio grouping of generated families. ([detail](#shared-implementation-priorities))
- **P2** · R6 · `TRECH_FLOW`: adopt `validate()` in more scenarios and add a `ctx` call-site preset (needs hook-source analysis). ([detail](#shared-implementation-priorities))
- **P3** · R5 · Nuclear cycles: event-level transmutation/decay tallies with Geant4 process attribution. ([detail](#shared-implementation-priorities))
- **gated** · Research sponsorship: scope a pilot observable/domain with named owners, validate credit allocations and staffing/compute estimates, establish partner interest (owner decisions, not agent work). ([detail](#research-sponsorship-and-pilot-scoping))

## Collaborator introduction (2026-12-11)

- [x] Established the [collaborator presentation](../../docs/TRECH-collaboration-presentation.pptx)
  as the maintained introduction and linked it from the project and documentation entry points.
  The [project handbook](AGENTS.md#docs--docs) owns the refresh workflow.

## Reader walkthrough and reference navigation (2026-11-20)

- [x] Shortened the root introduction and moved example discovery, build and CLI usage,
  evidence interpretation and media navigation into their owning documentation pages.
- [x] Added linked explanations of systems and fields, Geant4 and LibTorch handoffs,
  runtime scale and domain selection, and mathematical foundations. Added direct
  API anchors and worked examples that can be followed with an existing build.
- [x] Expanded the root introduction with five distinct recorded experiments. Captions identify
  the transport, model or comparison evidence behind each preview and link to scenario details.
- [x] Added bulk water, the shaken glass and polyurethane foam to the README alongside
  butane, plus native Studio screenshots. Added current committed previews to the catalog
  and the corresponding scenario walkthroughs.
- [x] Featured the simulated 3D brain phantom in the README’s magnetic-resonance section
  with links to the scenario and reconstruction driver.
- [x] Embedded the existing 1280×720 charted replays for bulk water, the shaken glass,
  the glass furnace and polyurethane foam, with links to their Studio versions.
- [x] Made human-facing documentation part of every code or project change. The root
  instructions and project workflow require an explanation in the owning docs topic.

## Documentation navigation (2026-11-19)

- [x] Moved the root gallery to [`docs/previews.md`](../../docs/previews.md) and categorized
  the documentation into ten topic folders, with a [root index](../../docs/README.md) and
  recursive README navigation in all 22 directories, including screenshot and vendor assets.
- [x] Rebased Markdown/HTML image links, repository references, report-generator defaults,
  purity-report discovery/pre-commit matching and Studio's purity-index consumer. Preserved
  the original roadmap concept and vendored Geant4 HTML/image bytes.
- [x] Checked local link resolution, recursive index coverage, committed-media coverage,
  generated-report freshness, shell syntax and the focused Studio panel tests.

## Short-term next steps

### Research sponsorship and pilot scoping

The [investor presentation](../../docs/project/investors-presentation.md) proposes a bounded research
release, with up to €50,000 in AI development credits as a planning assumption. It is not a
validated cost estimate or a commitment to complete the full roadmap.

- [ ] Scope a pilot observable, material family, operating domain and independent acceptance
  criteria with named scientific and engineering owners; use the existing
  [inference](../engine/inference/ROADMAP.md) and [Studio](../studio/ROADMAP.md) workstreams.
- [ ] Validate credit allocations and separately estimate specialist staffing, CPU/GPU/cluster
  use, storage and experimental validation before funding commitments.
- [ ] Establish partner interest and sponsorship terms; CERN and ESA are proposed prospects,
  with no interest or endorsement established by the presentation.

### Shared implementation priorities

This retained shared planning snapshot includes steps with later landings; its open items are now
in the priority queue above and in the owning branches' queues. Check the current
[dependency/backend plan](../tooling/dependencies/ROADMAP.md) and
[runtime plan](../engine/runtime/ROADMAP.md) before treating an older item as still open.

- Extend analytic cross-checks beyond Beer-Lambert (the framework is data-driven via `AnalyticCheckResult.measuredField`). **[charged-particle CSDA range landed 2026-06-30]** `analytic_csda_range.js` derives the CSDA range from Geant4's own stopping power (`G4EmCalculator::GetCSDARange`) and compares it to a new `primary_mean_track_length_mm` tally — 20 MeV proton in water, derived 4.282 mm vs measured 4.266 mm (0.38%); guarded by `analytic_csda_range_cross_check`. **[photofraction landed 2026-07-02]** `analytic_photo_fraction.js` predicts the photoelectric process-branching ratio `sigma_phot/sigma_total` from the SAME per-process cross sections Beer-Lambert sums and compares it to a new `primaries_photoelectric_first_fraction` tally (the fraction of primaries whose first discrete interaction is photoelectric, classified through QBBC's `G4GammaGeneralProcess` wrapper by EM subtype) — 30 keV gamma in water, derived 0.3908 vs measured 0.3931 (0.59%); guarded by `analytic_photo_fraction_cross_check`. Unlike the two attenuation/range checks this one tests the process CHOICE (branching), and is slab-thickness independent. **[Klein-Nishina Compton transfer + photofraction energy sweep landed 2026-11-06]** `analytic_compton_transfer.js` compares the free-electron KN mean energy-transfer fraction `σ_tr/σ` with Geant4's sampled first-Compton `(E−E')/E` (662 keV in water: 0.3816 vs 0.3825, 0.26%, z=+0.56) and bounds the measured maximum by the Compton edge; `analytic_photo_fraction_energy_sweep` reruns the photofraction at 10–100 keV via `--param energy_mev` (all |z| < 1, 57× span). **[binned KN spectrum + pair-production threshold/branching landed 2026-11-07]** the Compton check also grades the 20-bin `u = T/T_max` spectrum shape (χ² = 10.5/19) and `analytic_pair_production.js` compares `σ_conv/σ_total` with the measured first-conversion fraction (10 MeV: 0.2339 vs 0.2365, z = +0.83; exactly zero below 1.022 MeV). **[KN angular distribution landed 2026-11-07]** the Compton check also grades the scattered photon's direction (`<cos θ>` z = −0.41, 20-bin `cos θ` χ² = 12.6/19) and the free-electron energy-angle closure (max residual 3.3e-16). **[photonuclear-aware totals + giant-dipole check landed 2026-11-07]** photon `mu_total` now includes Geant4's gamma inelastic cross section; the pair sweep reaches 30 MeV and a `photonuclear_fraction` check peaks at 23 MeV (0.0491 derived vs 0.0501 measured, z = +0.55). **[photonuclear final state landed 2026-11-07]** four-momentum closure (≤ 2.2e-12), target-isotope identity and the two-body ejectile edge pass at 15/23/30 MeV (`analytic_photonuclear_final_state`); the reported yields show Geant4 11.4's `GammaNPreco` sends 16O mostly to α break-up (0.006 n per absorption at 23 MeV), a recorded channel-mix gap. Details and next checks (bound-electron Compton, independent XCOM/IAEA, photonuclear channel mix) live in the [simulation roadmap](../engine/simulation/ROADMAP.md).
- Use `docs/validation/validation_summary.md` to track baseline H2O run metrics and watch for regressions as physics/optics work expands.
- Refresh validation outputs after example refreshes (container volumes, explicit materials, nested geometry).
- **Hook runtime guardrails (2026-11-22):** the `onInit` whitelist now includes source origin and
  worker count. Malformed vectors and ignored fields surface in the override report. The
  [runtime roadmap](../engine/runtime/ROADMAP.md#initialization-override-guardrails-2026-11-22)
  describes the rules. Earlier landings included per-callback emit caps, step detail and run ID.
- Extend determinism controls beyond mode selection (strict/predictive implemented) and add guardrails for mixed runtime workflows.
- Define the TorchScript model output contract (label string or 1-2 value tensor) and add a LibTorch-backed smoke test once LibTorch is available.
- Expand system observables beyond current density + event energy moments (mean/variance/stddev) as new per-run accumulables land. **[event-deposit shape landed 2026-11-09]** stderr, min/max, zero-deposit fraction, skewness and excess kurtosis (`system_event_edep_*`, power-sum accumulables, shape withheld below the cancellation floor), gated by `system_event_edep_shape_consistent` (100 keV Beer-Lambert run, 20,000 events: zero fraction 0.432 ≥ uncollided 0.422, skew 2.60, excess kurtosis 9.0) and shown verbatim in Studio's Run summary. **[provenance copy landed 2026-11-09]** the `run_end` provenance record now carries the same shape fields (`null` skew/kurtosis when undefined; `run_start` unchanged). **[secondary multiplicity + track length landed 2026-11-10]** `system_event_secondaries_*` (with a variance/mean dispersion index) and `system_event_track_length_*_mm` share the deposit's power-sum summary, are gated by `system_event_multiplicity_consistent` (Beer-Lambert: 0.872 secondaries/event, zero-secondary fraction 0.434 ≥ uncollided 0.422, dispersion 1.16) and appear in Studio's Run summary. **[per-species multiplicity landed 2026-11-11]** `system_event_secondaries_<species>_*` (gamma/electron/positron/optical_photon/neutron/other) sum to the total and are graded inside `system_event_multiplicity_consistent` ([simulation roadmap](../engine/simulation/ROADMAP.md)). **[per-volume deposit shape + provenance copy landed 2026-11-11]** `volume_event_edep` gives every `scoreEdep` volume the per-event shape (mean × events reproduces `volume_edep_mev`), graded by `system_volume_event_edep_consistent` on `geometry_procedural_assembly`; multiplicity/track-length/species/per-volume fields are copied into `run_end` provenance. **[per-event histograms landed 2026-11-11]** `system_event_edep_histogram` (fixed log10 bins) and `system_event_secondaries_histogram` (exact then octave bins) are integer-count, worker-count-independent tallies, graded by `system_event_histogram_consistent` and listed in Studio's Run summary. **[track-length + per-volume histograms landed 2026-11-12]** `system_event_track_length_histogram` and `volume_event_edep.<name>.histogram` share the deposit's log10 grid, are worker-count independent (1 vs 4 threads identical) and are graded by the existing histogram and per-volume cases. **[per-species multiplicity histograms landed 2026-11-12]** `system_event_secondaries_<species>_histogram` shares the total's integer-then-log2 layout (1 vs 4 threads identical on a 10 MeV pair run) and is graded inside `system_event_histogram_consistent`. **[per-volume track length + created secondaries landed 2026-11-12]** `volume_event_track_length` / `volume_event_secondaries` use the deposit's pre-step attribution (a secondary counts where it was created), are worker-count independent and are graded inside `system_volume_event_edep_consistent`. **[per-step volume cache landed 2026-11-12]** a per-thread physical-volume → index cache replaces the per-step name hash; per-volume scoring as a whole is below run-to-run timing noise on a 20,000-event assembly run. **[per-volume species split landed 2026-11-12]** `volume_event_secondaries.<name>.species` splits created secondaries by class (sums to the volume total, within the event species means). **[per-volume stepping-class split landed 2026-11-14]** `volume_event_edep.<name>.species` / `volume_event_track_length.<name>.species` split each volume's deposit and step length by the stepping particle's class (sums to the volume mean; graded inside `system_volume_event_edep_consistent`). **[system-level stepping-class split landed 2026-11-14]** `system_event_edep_species` / `system_event_track_length_species` split the whole event the same way, graded inside `system_event_multiplicity_consistent` (a non-primary class steps exactly where one was created). **[proton/alpha/ion classes landed 2026-11-14]** the class set now splits protons, alphas and other nuclei out of `other` (23 MeV photonuclear: 84 p, 1962 α, 369 ions; graded against the final-state tally).
- Keep `CHARTS.md` aligned with runtime changes (workflow, Geant4 wiring, outputs, stratification/prediction).
- Stage a CNT milestone track in parallel to validate config/output coherence without diverging from the H2O baseline.
- Improve geometry authoring beyond primitive shapes: scene graph/nesting, imports (GDML), and procedural generators for complex assemblies. **[procedural generators landed 2026-11-10]** [`js/trech_geometry.js`](../../js/trech_geometry.js) (`TRECH_GEOMETRY`) emits engine-native nested volumes from `grid`, `ring` (optionally oriented), `layerStack` and `concentricShells`, and a read-only `audit`/`assertClean` pre-flight reports sibling overlaps (exact for unrotated, own-axis-spun and quarter-turned solids; rotated AABB `possible` otherwise), escapes from the world/medium/unrotated box parents, duplicate names and unknown parents — Geant4 places overlapping volumes silently and DetectorConstruction runs no overlap check. `trech_geometry_generators` covers generators, errors, audit cases and the C++ parser round-trip; [`geometry_procedural_assembly`](../../examples/scenarios/geometry_procedural_assembly/geometry_procedural_assembly.js) (20 generated volumes, 1.25 MeV gamma, 400 events) passes its 11 declared checks with no geometry substitution. **[engine overlap check landed 2026-11-10]** after construction the engine samples each placed solid's surface with a private RNG, asks the built Geant4 solids for protrusions and sibling overlaps, and records `overlap` issues plus a `geometry_overlap_check` provenance block (`geometry.overlapCheck`, on by default, hash-neutral); it found silent overlaps in four example scenarios, now fixed with before/after validation (all affected cases still pass; see the [simulation roadmap](../engine/simulation/ROADMAP.md)), and overlaps show in Studio's Run summary/Outliner. Still open: GDML import, boolean/union solids and Studio grouping of generated families.
- Continue de-colliderizing terminology: parser now accepts `environment`/`medium` aliases for `detector`; next extend alias visibility across examples/docs/CLI hints without breaking existing configs. **[alias-collision preset landed 2026-11-10]** the `TRECH_FLOW` `environment` preset flags a key set to different values in more than one alias (the parser merges `environment` → `medium` → `detector`, so the later one silently wins) and a non-object alias; all 67 scenarios pass. **[example migration landed 2026-11-10]** 56 example scenarios now author `environment`; each was migrated only when `trech inspect` matched exactly after mapping the block name (all did), and real-run config hashes for `hello_world`, `water_box` and `analytic_beer_lambert` are byte-identical (the canonical serialization keeps `detector`). Studio completion offers `environment`/`medium` with the same members. **[MRI hand migration landed 2026-11-10]** both MRI scenarios now author `environment` (config hash and emits byte-identical for `testscenario_magnetic_resonance`), so every example does. **[script configs landed 2026-11-11]** `scripts/validate_inference_resim.py`, `validate_strict_worker_transport.py` and `validate_particle_molecule.py` now author `environment` (a generated `molecular_probe` config gives the same canonical config hash and byte-identical scores under either key), and the `docs/architecture/structure.md` example matches `hello_world.js`; README examples already used `environment`. Deliberately kept: `tools/torch/build_particle_{molecule,observer}_models.py` hash the generated script bytes into committed model provenance and harvest caches, so renaming the key there would invalidate them without a physics change — migrate on the next deliberate rebuild; `distill_discrete_scenario_operators.py` writes a synthetic provenance `config_json`, which is canonical and keeps `detector`. **[CLI hint landed 2026-11-17]** `trech --help` ends with config notes naming the `environment`/`medium`/`detector` aliases, their merge order and the canonical `detector` key; README already documents them, so the terminology item is closed (the two torch build scripts above still migrate on their next deliberate rebuild).
- Expand flow-oriented JS authoring (`TRECH_FLOW`) beyond current helpers (defaults/derive/normalize/finalize/require) with reusable validation presets while preserving the JS -> JSON boundary. **[validation presets landed 2026-11-09]** read-only `run`/`beam`/`materials`/`geometry`/`models` presets, `check`/`validate`/`TRECH_FLOW.check`/`definePreset`, and `scripts/audit_flow_presets.py`; the first audit found `optics_surrogate_demo` naming an undeclared `"air"` world (now `G4_AIR`; Geant4 already fell back to `G4_AIR`, so only its config hash changed) and all 67 example scenarios now pass. **[hooks/determinism presets, geometry preset fix, provenance geometry report landed 2026-11-09]** new `hooks` (unknown/duplicate names, non-integer guardrails, registrations without a `TRECH_HOOKS` function) and `determinism` (modes the engine coerces to strict, `predictive` contradictions) presets; the `geometry` preset had checked flat `parent`/`sizeMm` keys the engine never reads and now mirrors DetectorConstruction's nested `shape`/`placement` reads (flat keys are reported as ignored, forward parent references as world placements). The C++ substitutions are no longer silent: DetectorConstruction records material/parent fallbacks and unbuilt volumes into a provenance `geometry_resolution` block (and a `TRECH geometry:` stderr line), shown in Studio's Run summary. `config_flow_language` adopts `validate("all")` with an unchanged config. All 67 scenarios pass the stricter audit. Next: adopt `validate()` in more scenarios, a `ctx` call-site preset (needs hook-source analysis), and marking skipped/re-parented volumes in Studio's 3D Scene layer (the Outliner marks them since 2026-11-10).
- Extend nuclear-cycle analysis beyond static consistency/Q-value checks by adding event-level transmutation/decay tallies (Geant process attribution) for scenario-level closure metrics.
- Bootstrap the real-time 3D lab runtime path: support a live command stream (`patch`, `simulate`, `snapshot`, `quit`) over canonical JSON config so users can interact without a fixed JS scenario.
- **Studio desktop UI:** continue the [shared desktop workstream](../studio/ROADMAP.md#studio-desktop-ui), especially
  [M2 visual editing](../studio/authoring/ROADMAP.md#milestone-2--real-time-scenario-editing) beyond bounded transport drafts: gizmos and `SceneModel → runnable .js`
  (inspector → live `trech lab` patches landed 2026-12-05). The existing PySide6/wgpu client already reads
  runs, replays recorded state and exposes the cascade; [AGENTS.md](../studio/AGENTS.md#studio-desktop-ui)
  owns its client/layering contracts. Stack rationale and M0–M4 status are recorded in the [Studio roadmap](../studio/ROADMAP.md).
- Use LibTorch/TorchScript for fluid-scale statistical modeling; wire incremental learning as the runtime evolves.
- Long-term: keep the C++ config surface physics/chemistry agnostic, relying on JS scenarios and lab command streams to express combinations.

## Long-term structure

- core/ (config, provenance, storage)
- js/ (runtime + bindings)
- sim/ (Geant4 integration and scoring)
- chem/ (species registry, reaction network, RD engine, DNA bridge)
- ml/ (TorchScript runtime + feature pipelines)
- data/ (curated datasets; new PubChem runtime fetches should go to build-local cache dirs)
- bench/ (benchmarks, manifests, reproducible datasets)
- docs/ (architecture, APIs, user guides)
- thirds/ (submodules and vendored dependencies)
