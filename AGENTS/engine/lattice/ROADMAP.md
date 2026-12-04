# Lattice methods and field-evolution arbitration — roadmap

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../ROADMAP.md) · [Handbook](AGENTS.md)

Related owners: [Learned state and pair operators](../operators/ROADMAP.md) · [Water and fluid comparisons](../../scenarios/fluids/ROADMAP.md) · [Lava lamp thermofluid](../../scenarios/fluids/lava/ROADMAP.md) · [Scenario law migration ledger](../../scenarios/migrations/ROADMAP.md).

Maintain work in its owning branch. Dated results apply to the recorded checkout; they do not validate subsequent changes.

## Priority queue

Every open item of this branch, highest priority first. The dated records below are delivery
history: the "Residual" and "Next" notes inside them are tracked here, and this queue wins
where they disagree. Keys and route steps: [priority keys](../../ROADMAP.md#priority-keys) ·
[implementation route](../../ROADMAP.md#implementation-route). When an item lands, delete it here, add a
dated record below, and queue its residuals in the same change.

- **P1** · R3 · Make the arbitration beat the best full-coverage single method in every phase, not only overall. The lamp now wins overall (0.100 vs 0.127 K) and in its first and last windows, but only ties conduction in the middle window (0.099 vs 0.100 K, oracle 0.020 K). The furnace's heating window only ties persistence (48.8 vs 49.0 K, oracle 24.0 K). Candidates: per-domain policies instead of one global policy; the learned operator's abstention (it covers 49 % of furnace cells while heating); and the blind first informative call, where only the median prior is possible. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R3 · Open question: should continuum fields emerge from the engine? Scenarios no longer declare fields (2026-11-20); only validation companions do, to grade. If fields should emerge, the engine would derive them from the declared materials, composition and structure: the region and cells from geometry volumes (the canonical config carries their shapes, placements and materials), the transport properties from the cascade over the Geant4 base, and the exchanges from contacts and conditions. The validation declarations would then grade that emergent field. Decide with the owner first. ([detail](AGENTS.md#points-to-keep-stable))
- **P2** · R4 · Held-out grading on the scenarios. Export and frozen restore now exist (`export_state`, `options.warm_start`, 2026-11-20). Run the lamp (heater 318 K) and the furnace (1820 K) from a state exported on their default conditions as the gate-2 evidence. ([detail](#promotion-gates))
- **P2** · R4 · The `learned_operator` forgets (default `DomainLearner` forgetting), so an exported state covers only the late phase it saw last. Deployed frozen on its own regime, it predicted 14% of cells in the opening window, against 51% while it was learning; it abstained on the rest. Its law is time-invariant by design (`tendencyPredictor` off), so give it a stationary reservoir. That changes the pinned lamp and furnace records, which must be re-pinned in the same change. ([detail](AGENTS.md#cross-run-state-2026-11-20))
- **P2** · R4 · Teacher-only grading. On the lamp and the furnace, the reference is the scenario's own authored column or operator output. The `learned_operator`'s wins (0.067 K lamp, 2.3 K furnace on its cells) therefore measure how well it distils that teacher, not physical accuracy. The summary labels them since 2026-12-03 (`reference_kind: "teacher"`, `independent_anchor: false`, [record](#2026-12-03--convective-walls-and-the-reference-kind)). Remaining: add a teacher-free score next to them: twin self-consistency for every method, or a Geant4/measured anchor where one exists. Gate 4 (independent anchor) still blocks adoption until then. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R4 · Twin evidence is biased high. The self-consistency twin is coarser than the main lattice (`twin_ratio` default 1.5, `FieldMethods.hpp`), so the twin-vs-main difference overstates the main lattice's own error. Where no reference exists, that biases the arbiter against the lattice methods. Estimate the main lattice's error instead, for example with a Richardson-style correction from two twin ratios or a finer twin on a sub-window, and check on the lamp that the corrected estimate tracks the reference-graded error. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R2 · The furnace's declared diffusivity, the cascade `conduction_coefficient` (0.0185 s⁻¹ per face) times pitch², makes the conductive lattice 74–85 K off in every window. The run's own illustrative pair law is 0.004 s⁻¹ for batch|batch. Either the cascade output or the declaration mapping is wrong; the engine's verdict says the declared property does not describe the charge. Reconcile them, and the floor/roof coupling declared at the same coefficient. ([detail](AGENTS.md#recorded-arbitration-on-the-glass-furnace-default-150-ticks-2026-11-19))
- **P2** · R3 · More registered methods: a free-surface lattice, a set-network learned operator over each cell's neighbours, and offline-trained surrogate checkpoints registered as field methods. The registry takes each as one `registerFieldMethod` call. (`lattice_dirichlet` landed 2026-11-28.) ([detail](AGENTS.md#points-to-keep-stable))
- **P2** · R5 · Declared walls on a real system: `lattice_dirichlet` is graded only on the exact two-wall conduction solution in `trech_field_evolution`; no validation companion declares `boundary.walls`. Declare the furnace's floor and roof (or the lamp's heater plate) where the authored model holds a face, and record whether `lattice_dirichlet` wins those cells over the exchange-driven lattices. A wall value must be a declared condition of the system, never a fitted number. ([detail](#2026-11-28--dirichlet-walls-from-declared-boundary-values))
- **P3** · R5 · Heated-floor convection in 3D: the convective lattice's held walls are graded only by conduction (no body force) in `trech_field_evolution_walls` and by the D2Q9 core lattice's Rayleigh–Bénard onset in `trech_lattice_continuum`. Grade a 3D heated-floor box through `FieldEvolution` above and below its onset (the critical Rayleigh number of a finite box with no-slip side walls is higher than 1708 and needs a published reference), in its own CTest entry, since the Mach-bounded timestep makes it slow. ([detail](#2026-12-03--held-walls-at-a-bounded-scalar-relaxation-and-a-split-test))
- **P2** · R3 · Declare continuum fields in more scenarios:
  - solute transport in `testscenario_osmotic`/`testscenario_efflux`, a particle-count field that needs a `sphere` region and noise-aware grading;
  - the `aerodynamics_reference` gas, which is strict-only today and needs a predictive switch; its compressible flow is outside every current method, so persistence or the learned operator should emerge;
  - the `glass_of_water_shaken` free surface.

  ([detail](AGENTS.md#goal))
- **P2** · R4 · Deterministic learner capacity. `hostComputeBudget()` times the host, so unpinned predictive arbitration varies run to run (furnace middle window 0.39–0.70 K). Recorded runs pin `TRECH_COMPUTE_BUDGET` and the summary records it. Decide whether engine-internal learners should take a declared capacity by default. ([detail](AGENTS.md#points-to-keep-stable))
- **P2** · R2 · A cascade output for the carrier's own viscosity: the lamp's declaration borrows the effective dynamic viscosity that drives wax drag. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R7 · Cost: the convective lattice dominates (3.9·10⁸ cell-steps on the lamp) yet is selected for 1–3 % of cells. Its free-fall timestep bound is ≈50× more conservative than the observed flow (Mach 0.0026). Add a deterministic, observed-Mach-controlled dt and kernel speed-ups (loop fusion, deterministic threading). Consider letting the arbiter's evidence pause a method that has not been selected for many calls, with a periodic probe. ([detail](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19))
- **P2** · R5 · Temporal convergence of the convective lattice (Mach target 0.15 → 0.075) since the staggered-mode fix, and an independent 3D convection anchor with uncertainty at the lamp's aspect ratio. ([detail](#promotion-gates))
- **P3** · R6 · Studio: show the per-cell selection, method fields, coverage, policies and per-method error domains from the `field_evolution` emits. ([detail](AGENTS.md#source-map))
- **P3** · R5 · Measure the residual after overlap nudging on non-aligned grids in the lamp and furnace, including the convective twin, and compare it with their graded one-step error before changing the correction. ([detail](#overlap-projection-and-nudging))
- **gated** · Adoption (owner): once the gates below pass, decide whether a scenario such as the lamp adopts the engine's arbitrated `field` instead of its authored column, retiring the column to a validation reference through the [migration ledger](../../scenarios/migrations/ROADMAP.md). ([detail](#promotion-gates))

## 2026-12-03 — The on/off invariant, automated

- [x] Bug found on the way: the furnace's companion read `engine_field_evolution` only in its
  first hook, so the CLI, which checks overrides once the script has loaded, refused
  `--param engine_field_evolution=false` as unknown. The furnace could not turn the companion
  off. It now declares the parameter while loading (`observeFrameEmits`, as the lamp does) and
  reserves its one emit from it: the default config is unchanged (`trech inspect` differs only
  in listing the parameter), and with the companion off the per-callback budget is one lower.
- [x] CTest `trech_field_evolution_invariant` ([`test_field_evolution_invariant.py`](../../../tests/test_field_evolution_invariant.py))
  runs the lamp (30 s, 10 ticks) and the furnace (20 ticks) with the companion on and off: the
  `false` runs write no `field_evolution` emit, the `true` runs write one per frame or tick
  (`feeds_back: false`, summary `reference_kind: "teacher"`), every other emit is byte-identical
  in order, and the scores differ only in the emit count, the emit guardrail and the lattices'
  law checks. About 20 s.
- [x] Default-horizon rerun (the open item since the 2026-11-20 move): the furnace (150 ticks,
  152 vs 151 + 1 emits) and the lamp (default duration, 123 vs 121 + 2 emits) write
  byte-identical normal-path emits with the companion on and off. With it on the furnace takes
  43 s against 4 s and the lamp 117 s against 19 s (the arbitration's cost, queued under R7).
- [x] `scripts/run_validation_suite.sh` gates on `trech_lattice_continuum` and every
  `trech_field_evolution*` entry before any scenario run (`SKIP_FIELD_GATE=1` skips it).

## Overlap projection and nudging

- [x] (2026-12-04) `synchronise` reuses the most recent projected field and skips a zero
  correction. The formal-law conformance test exercises exact aligned projection, residual
  blending across a staggered boundary, and partial references on the registered method.
  [Overlap proof and conformance](../formal/ROADMAP.md#overlap-projection-2026-12-04).

## 2026-12-03 — Held walls at a bounded scalar relaxation, and a split test

- [x] With walls declared, the convective lattice bounds its timestep so its D3Q7 scalar stays at
  τ⁻ ≤ 1 (κ·dt/dx² ≤ 1/8). The default scalar magic then gives Λ ≤ 1/4, which keeps the
  anti-bounce-back wall on the half-way plane. At the viscous bound alone the scalar ran at
  τ⁻ = 2.5 (Λ = 1) and the wall sat off that plane. On the two-wall conduction case its RMSE fell
  from 0.0073 to 0.0012, now equal to `lattice_dirichlet`'s, and the case asserts within 2×. The
  bound applies only with declared walls, so no current run changes. A smaller dt keeps every
  `Trech.Methods.Timestep` bound.
- [x] `test_field_evolution` takes a case group: `core` (cases 1–4), `walls` (case 6) and
  `cross_run` (case 5), registered as `trech_field_evolution`, `trech_field_evolution_walls`
  and `trech_field_evolution_cross_run`. In parallel they take about 23 s, against 85 s for the
  single entry. With no argument the executable still runs every case.

## 2026-12-03 — Convective walls and the reference kind

- [x] Walls for the flow lattice: `lattice_convective` now holds the declared `boundary.walls` in
  its D3Q7 scalar and in its twin's, by the anti-bounce-back links `lattice_dirichlet` uses
  (`FieldMethods.cpp`, one flag passed to both lattice builds). Without walls nothing changes, so
  the lamp and the furnace (no walls declared) are untouched. The summary records
  `lattice.dirichlet_walls` and `twin.lattice.dirichlet_walls`.
- [x] Analytic cross-check (`trech_lattice_continuum` case 12): Rayleigh–Bénard onset. A D2Q9 +
  D2Q5 layer, periodic in x over 2H (wavenumber π/H), H = 16, Pr = 1, floor held at +½ and roof
  at −½, starts from the exact conduction profile plus a 10⁻³ roll. The roll's temperature
  amplitude decays at Ra 1500 (rate −1.64 per diffusive time H²/κ) and grows at Ra 1900 (+1.43);
  the interpolated onset is Ra 1713.6 against 1708.5 from linear stability between rigid walls
  (Chandrasekhar 1961), within the 2 % the case allows. The kinetic energy is not used: the
  linear buoyancy profile leaves a steady velocity residual from the discrete hydrostatic
  balance (about 5·10⁻⁸ at Ra 1000), which hides a slow decay.
- [x] `trech_field_evolution` case 6 adds a viscous run with no body force: with walls the
  convective lattice's RMSE is 0.0073 (0.030 without walls), against `lattice_dirichlet`'s 0.0012.
  The gap is the scalar's TRT wall placement at τ⁻ = 2.5 (queued above).
- [x] Reference kind: `ctx.evolveField` takes `reference_kind` (`teacher`, `analytic`,
  `measured`, `geant4`; default `unlabelled`, others refused). Each graded call and the summary
  report it, the summary adds `independent_anchor` and, for a teacher, a `grading_note`. The lamp
  and furnace companions declare `teacher`; the exact two-wall case declares `analytic`.
  `trech_js_runtime` checks the declaration, the default and the refusal. Labels only: no method,
  selection or number changes.

## 2026-11-30 — Scalar lattices stop on a non-finite value

- [x] `advanceScalarLattice` (`lattice_conductive`, `lattice_dirichlet`) had no stop, so a
  non-finite value kept stepping and only the arbiter's error dropped the method. `scalarStep`
  now returns false, before streaming, when a cell's start-of-step value is not finite, and the
  advance flags `nonphysical`; `Lattice::advance` returns false for scalar-only lattices too, so
  the field method fails with the step and time of its last completed step. The coupled path
  checks the start-of-step scalar before the flow step, so a non-finite scalar no longer lets the
  flow stream alone: the pair stays at the last completed step, as the
  [stop law](../formal/AGENTS.md) states. Only non-finite values stop: the field methods evolve
  `value − offset`, which may be negative.
- [x] Test (`trech_lattice_continuum` case 11): an infinite constant source stops a scalar-only
  D3Q7 box after 1 of 50 steps (it previously ran all 50); a NaN added to a coupled box's scalar
  stops it with 3 completed steps and the flow's mass unchanged. Release CTest 89/89.
- Not covered: a negative value of a field that must stay non-negative (no declaration says
  which fields are).

## 2026-11-28 · Dirichlet walls from declared boundary values

- [x] Declaration: `ctx.evolveField` takes `boundary: {walls: [{face, value}]}` (box faces
  `x±`, `y±`, `z±`; cylinder `z-`, `z+`, `side`), parsed into `FieldRegion::walls`.
  `FieldEvolution` refuses an unknown or repeated face and a non-finite value; wall values
  widen the field span. Declarations without walls are unchanged apart from one new excluded
  entry in the summary (`lattice_dirichlet`, reason `no Dirichlet walls declared`).
- [x] Method: `lattice_dirichlet` (family `lattice`), the conductive D3Q7 lattice whose links
  into a declared face use the lattice's anti-bounce-back Dirichlet rule at the face value;
  undeclared faces stay zero-flux. The summary records `lattice.dirichlet_walls`. One registry
  entry: arbitration, reports and export pick it up unchanged.
- [x] Validation (`trech_field_evolution` case 6): a 120 mm box of 8 cells starting at 0 with
  walls `z-` = 1 and `z+` = 0, graded every 4 s for 240 s against the exact series solution
  averaged over each cell (400 terms). RMSE: `lattice_dirichlet` 0.0012, `lattice_conductive`
  0.031, persistence 0.024, learned operator 0.024; `lattice_dirichlet` selected for 96 % of
  cells. Arbitrated 0.021 over the run because the blind first informative call dominates
  (first window 0.036 against 0.0020); the later windows track it (0.0002 and 0.0001, oracle
  0.0001), which the case checks. `trech_js_runtime` checks the JS declaration and the refusal
  of a `side` face on a box.

## Promotion gates

A scenario may adopt the engine's arbitrated field only when all of these hold on the recorded
checkout:

1. **Verification:** `trech_lattice_continuum` and `trech_field_evolution` pass.
2. **Arbitration gain:** the arbitration beats the best full-coverage single method and
   persistence on held-out time (another condition with frozen learners), not only in later
   windows of the same run.
3. **Convergence:** halving the lattice cell or the Mach target changes the arbitrated field by
   less than 5 % of its span.
4. **Independent anchor:** the reference used for adoption is a measurement or an external
   benchmark with stated uncertainty, not only the scenario's own authored law.
5. **Property provenance:** every declared property comes from a recorded cascade output or a
   Geant4 fact, with held-out error metadata.
6. **Owner decision:** the gated item above, recorded here with the scores that justified it.

## 2026-11-20 · Field declarations moved out of the scenarios

- [x] Principle (root `AGENTS.md`, *A scenario forces nothing*): a scenario forces nothing
  about how the engine organises its system. It declares no continuum field; only a
  `.validation.js` companion may, to grade the engine's methods.
- [x] `lava_lamp` and `glass_from_sand` now call their companion's `observeFrame` with their
  observed state. The region, cells, properties, exchanges, the reference and the
  `ctx.evolveField` call live in `lava_lamp.validation.js` and
  `glass_from_sand.validation.js`. The companion owns the `engine_field_evolution` parameter, and
  the lamp reserves the companion's emit through `observeFrameEmits`.
- [x] Proof of a pure relocation, run with the pinned budget before and after: both scenarios'
  `trech_hook_emits.jsonl` (including every `field_evolution` record) and `trech_scores.jsonl`
  are byte-identical, with the same config hash. Lamp: 244 emits, `660511b1c96e29f3`. Furnace:
  303 emits, `09d20fe422851825`.
- [ ] Not rerun: the `engine_field_evolution=false` path (inspect passes; the companion returns
  before declaring).
- Residual (queued above): whether fields should emerge from the engine is an open question; the
  validation declarations still hand-write the region, cells and properties.

## 2026-11-20 · Cross-run field state and the unseen-context prior

- [x] `ctx.evolveField` carries its arbiter and the learned operator across runs: `export_state`,
  plus `options.warm_start` and `options.frozen` at creation.
- [x] A restored `MethodArbiter` uses the median prior where every candidate's error law is
  remote. Held-out first-window RMSE fell from 0.320 to 0.142 (untrained 0.141, oracle 0.130).
  Non-restored arbitration is unchanged.
- [x] Probes that were not kept:
  - falling back to the recent leader left the held-out result at 0.320 and failed the in-run
    no-viscosity case;
  - applying the median fallback in-run regressed the frozen-reference and registered-method
    cases.
- Residuals (queued above): the operator's exported support covers only its late phase; the
  scenarios' held-out runs are still to do; the test runtime has doubled.

## 2026-11-18 · Lattice module, native kernel and lava-lamp companion

- [x] `js/trech_lbm_reference.js` (since removed; see below): D2Q9/D3Q19 TRT flow (Guo
  forcing, link-wise bounce-back, moving walls); D2Q5/D3Q7 TRT scalar (zero-flux or
  anti-bounce-back Dirichlet walls, relaxation source); Boussinesq coupling with a per-step mean
  reference; units, applicability assessment (stability envelope, observed Mach number, maximum
  principle, staggered-mode share), sampling and dual-run scoring (`trech_lbm_comparison_v1`).
- [x] Native `TRECH_LATTICE_ADVANCE` (physics-agnostic `LatticeKinetic.cpp`, no FP contraction),
  bit-identical to the JS loop.
- [x] `trech_lbm_accuracy` CTest with ten anchors: Taylor–Green, Kolmogorov and
  advection–diffusion at second order; Poiseuille, Couette and conduction exact to ≤ 10⁻¹¹;
  closed-box conservation ≤ 10⁻¹³; de Vahl Davis Ra = 10³ Nu = 1.1195 (benchmark 1.118); native
  parity; staggered-mode guard. Development-only check: the Ra = 10⁵ cavity on 64² gives
  Nu = 4.539 (4.519) and u_max = 34.38 (34.73).
- [x] Lava-lamp dual run on by default (`lbm_companion`, `lbm_cell_mm`, `lbm_mach_target`). The
  normal path is byte-identical on/off.
- [x] Purity audit counts only normal-path lines for coefficient density, so comparison modules
  no longer dilute it. This regenerated the report for `lava_lamp`, `polyurethane_foam`,
  `testscenario_efflux` and `testscenario_h2o_electrolysis_combustion`.
- **Defect found and fixed during the confrontation:** the first scalar default (TRT Λ = 1/4)
  gave τ⁺ ≈ 36 at τ⁻ = 0.507. The scalar's staggered modes then pumped the flow lattice's
  staggered momentum invariant through buoyancy. The 6 mm lamp showed 0.1–0.2 m/s of
  non-decaying, cell-alternating u_z with negative buoyancy power. The scalar now relaxes even
  modes at τ⁺ = 1, `assess` rejects a staggered share above 5 %, and anchor 10 locks both in.
- Spatial convergence for the lava lamp (4 vs 6 mm) passes the gate-3 bands: speed within 3 %,
  temperature within 0.4 % of the span.
- Free-running lamp confrontation (600 s, 6 mm): the lattice reproduced the stratified carrier
  column (temperature score 0.96–0.99, RMS ≤ 1.4 K) and sub-mm/s circulation (0.5–0.9 mm/s
  against the authored basis's 0.24–0.34 mm/s), with flow direction disagreeing.

## 2026-11-18 · On-the-fly (learned) applicability

- [x] Applicability is learned during the run, not decided by a textbook envelope. A twin
  lattice gives each cell's observed error; lattice-intrinsic descriptors give its context;
  `ctx.learnDomains` (`lbm_applicability`) learns error domains prequentially. The verdict is the
  learned share meeting the declared demand, per target and per run. The envelope is kept as
  `reference_assessment`. Divergence is caught and recorded as `failure`.
- [x] Generic module API: `localDescriptors`, `twinDiscrepancy`, `learnApplicability`,
  `applicabilityVerdict`. Fixture anchor 11 checks the evidence half: an identical twin gives zero
  error, plus coarse-twin evidence and wall distances.
- [x] Validated on the lava lamp (A default, B defect re-injected, C coarse). B was caught two
  frames before the staggered rule; C overturned the "≥ 6 cells across" rule; A establishes the
  temperature comparison and not the velocity one. Default run: 107 s with the companion and its
  twin and learner (16.5 s without).

## 2026-11-18 · Lattice and method selection moved into the engine

- [x] The scenario-side lattice was the wrong design: the lamp imported and wired the method, so
  the scenario decided where LBM ran. Removed: `js/trech_lbm_reference.js`, its fixture and
  `test_lbm_accuracy`, the `TRECH_LATTICE_ADVANCE` global, and every `lbm_*` lamp parameter and
  function.
- [x] Engine: `trech::lattice::LatticeContinuum` (the method) and
  `trech::ml::FieldEvolution` (statistical, prequential method selection by context domain).
  Exposed only through `ctx.evolveField`, where a scenario declares the system and passes an
  optional reference.
- [x] `trech_lattice_continuum` reproduces every earlier anchor in C++ with identical values.
  `trech_field_evolution` shows the selection following the evidence: lattice share 0.75 under a
  conducting reference; under a frozen one the arbitrated RMSE is 0.0047 against 1.11 for the
  best lattice.
- [x] The lamp only declares its carrier field (normal path byte-identical on/off). The engine
  chose conduction overall, convection in the early heating and persistence near steady state
  ([superseded record](#2026-11-19--method-registry-engine-wide-arbiter-learned-operator-and-the-glass-furnace)).
- [x] The root principle *Scenarios declare systems; prediction methods emerge from the engine*
  and the scenario pitfall note now prevent the same mistake with other features.


## 2026-11-19 · Method registry, engine-wide arbiter, learned operator and the glass furnace

- [x] **Registry.** `FieldMethod` interface and `registerFieldMethod`. `FieldEvolution` builds
  every registered method for the declared system, excludes those that cannot represent it
  (with the reason) and never names a method. A method added later joins without code changes;
  `trech_field_evolution` registers a test method and checks that it emerges.
- [x] **Domain-free `MethodArbiter`**, shared by every future multi-method path:
  - one error learner per method, learning log errors from the elements that method predicted;
  - learned-domain and recent-leader policies, scored by decayed log-ratio and total squared
    error;
  - evidence-set hysteresis toward the leader, and the median prior;
  - common-element RMSE, coverage and phase windows in the summary.

  Its test learns complementary methods per context domain (100 % correct late selections).
- [x] **`learned_operator`**, the first learned (non-lattice) field method. It is a
  `DomainLearner` with affine laws over the method-independent context, predicts each cell's
  increment per interval, and abstains where it is remote from its support.
  `DomainLearner::predict` (no side effects, with remoteness) supports it.
- [x] **Fixed:** an inapplicable method used to empty every arbitration row, because rows needed
  all methods. Now one learner per method, and exclusion at build time.
- [x] **`glass_from_sand` declares its charge temperature** (216 cells, box, no flow property).
  Normal-path emits are byte-identical on and off, and no emits are dropped. The engine
  excluded the convective lattice (no viscosity declared) and rejected the conductive lattice
  built from the cascade conduction coefficient ([record](AGENTS.md#recorded-arbitration-on-the-glass-furnace-default-150-ticks-2026-11-19)).
- [x] **Lava lamp re-recorded** under a pinned budget: the arbitration now beats the best
  full-coverage single method over the run (0.100 vs 0.127 K; it was 0.164 vs 0.127 K)
  ([record](AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19)).
- **Superseded record (2026-11-18, three methods, one joint learner):** conductive 0.127,
  convective 0.292 and persistence 0.358 K; arbitrated 0.164 K, oracle 0.094 K. The selection
  moved from convection (early heating) to conduction to persistence (near steady state).
- **Development findings,** each now a common mistake in the handbook:
  - absolute-error regression gave negative predicted errors;
  - squared-sum policies froze after a transient;
  - a quadratic basis made the learned increment jump 55×;
  - abstaining methods looked best on their own cells;
  - the unpinned budget changed results under load.
