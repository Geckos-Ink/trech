# Fields and field evolution

[Documentation home](../README.md) · [Engine index](README.md) · [What is a field?](../concepts.md#field) · [Scientific foundations →](../research/foundations.md#continuum-fields-and-lattices)

`ctx.evolveField(spec)` asks the engine to advance a named scalar field to a supplied
physical time. A field here is a value for each spatial cell, for example temperature in kelvin.
The method may represent the same region internally at a different resolution and
map its results back to those cells. This API runs in predictive mode. Current calls
come from validation companions observing the lava lamp and the glass furnace.

## Walk through a lava-lamp frame

<img src="../../studio/previews/lava_lamp.gif" width="360" alt="Recorded wax motion from the lamp scenario used in the scalar-field comparison">

The replay shows the lamp’s parcel state. The validation compares carrier temperatures in a
separate output stream.

1. On frame zero the [lamp's validation companion](../../examples/scenarios/lava_lamp/lava_lamp.validation.js)
   supplies a cylinder and the bounding boxes of its horizontal slabs, plus the
   initial temperature of each slab. Transport properties include diffusivity and,
   for the flow candidate, viscosity. The companion uses the same field `name` on
   later calls so the engine can retain its state.
2. At each output time the companion supplies the heater and cooler exchanges,
   the wax heat load, and the carrier-column temperatures as the grading reference.
   The field's `time_s` is the scenario's physical time. Several internal lattice
   steps can fit between two calls.
3. The engine's registry creates candidates that can represent the field. Each
   predicts separately, then a shared arbiter chooses per cell from available
   predictions. Reference values arriving on the call are used to score those
   predictions and update the state for the next interval.
4. The companion writes `field_evolution` records. `field` contains the arbitrated
   values, `selection` identifies choices and `methods` reports each candidate. The
   final summary compares their shared coverage, errors and policy choices.

```mermaid
flowchart LR
    A["Previous observed field + current interval conditions"] --> B["Engine candidates predict"]
    B --> C["Arbiter selects by context and past evidence"]
    R["Reference at the new time"] --> D["Grade and update"]
    C --> D --> E["Next interval"]
    C --> F["Emit predictions and diagnostics"]
    D --> F
```

| Candidate | How it proposes the next field |
| --- | --- |
| `persistence` | Carries the previous state forward as a baseline. |
| `lattice_conductive` | Uses a D3Q7 scalar lattice for diffusion and exchanges, with zero-flux walls. Each step's exchange moves a cell toward its target by the fraction rate·dt, without passing it while that fraction is at most 1 (the [relaxation-source law](formal_laws.md)). A lattice method whose fraction would exceed 1 in any cell fails with a reason and drops out of the arbitration instead of overshooting; the committed lamp and furnace stay below 0.031. If a cell's value becomes non-finite (infinite or NaN), the lattice stops before that step changes anything and the method drops out with a reason naming the failing step; before 2026-11-30 a scalar-only lattice kept stepping and only its growing error removed it. The fraction is the explicit rate·dt, the same step the lamp's and furnace's reference columns take; the exact 1 − exp(−rate·dt) matched those references slightly worse. |
| `lattice_dirichlet` | The same lattice with the declared `boundary.walls` held at their values. It is a candidate only when walls are declared. The walls are the only place the field gains or loses its total, and a channel between two walls settles on the exact linear profile between their values (the [Dirichlet-wall law](formal_laws.md)). |
| `lattice_convective` | Couples D3Q19 flow and D3Q7 scalar transport with buoyancy. Each step adds exactly the buoyancy force's momentum to a cell and no mass (the [Guo-force law](formal_laws.md)), and the temperature is carried at the flow's velocity (the [advection-flux law](formal_laws.md)). The buoyancy is measured about the instantaneous mean temperature, so it sums to zero and a uniformly warming region gains no momentum from it (the [mean-buoyancy law](formal_laws.md)). Each step updates flow and temperature simultaneously from the start-of-step state, so their order does not matter (the [step-order law](formal_laws.md)). When walls are declared, its temperature lattice and its twin hold them by the same links as `lattice_dirichlet`, with a timestep short enough to place them as exactly (it then matches `lattice_dirichlet` on the two-wall conduction test), so a heated floor under a cooled roof can drive convection. Between such walls a still layer starts to roll at the Rayleigh number linear stability predicts: the lattice test finds the onset at Ra 1714 against 1708.5. Here Ra = g·β·ΔT·H³/(ν·κ) compares buoyancy with viscous and thermal damping across a layer of height H. If a cell reaches a non-positive density, a non-finite momentum or a non-finite temperature, the lattice stops before that step changes anything and the method drops out of the arbitration with a reason naming the failing step and the time of the last completed one, for example `lattice diverged (nonphysical state) in step 154 of 400, after t = 12.3 s` (the [stop law](formal_laws.md)). |
| `learned_operator` | Learns cell increments from earlier transitions. It can abstain when a cell's context is outside its support. |
| `neighbour_set_operator` | Learns one transport law from earlier transitions and applies it to every cell's set of face neighbours. For each neighbour it forms four pair terms from the two values: their difference *d*, *d* times their mean, *d* times the mean squared, and *d*·\|*d*\|. Each term is weighted by the shared face's conductance (area over centre distance) and summed over the set, so the order of the neighbours never matters. A declared wall the cell touches joins the set at the wall's value. One linear readout over these sums and the call's exchange and load drives is fitted by ridge regression. The mean-dependent and \|*d*\| terms enter only when a BIC test says they reduce the error enough. Because every cell uses the same law and every pair term changes sign when the two cells swap, what one cell gains its neighbour loses: a closed field keeps its volume-weighted total (the [neighbour-set law](formal_laws.md)). The fitted first weight is an effective diffusivity, reported in `inferred_transport` next to the declared one. A prediction never leaves the range of the field, its exchange targets and its walls before the load is added. It abstains before its first fit and where a cell is far outside the rows it was fitted on. |

<details>
<summary>What the neighbour-set operator infers: lamp and furnace, 2026-12-04</summary>

The operator reads its transport from the observed field rather than from the declared
property, so its weights are a measurement. Both runs below used the default settings and a
pinned compute budget.

| Run | Declared diffusivity | Inferred diffusivity | Exchange weight | Its RMSE, last window | Best lattice, last window |
| --- | --- | --- | --- | --- | --- |
| Lava lamp (600 s) | 18.1 mm²/s | 14.1 mm²/s | 0.81 | 0.016 K | 0.089 K |
| Glass furnace (150 ticks) | 7.4 mm²/s | 1.5 mm²/s | 0.57 | 12.3 K | 74.6 K |

An exchange weight below 1 means the reference relaxes more weakly than the declared rate.
The furnace's inferred 1.5 mm²/s agrees with the run's own pair conduction law
(0.004 s⁻¹ × 20² mm² ≈ 1.6 mm²/s), not with the declared value. That is evidence for the
queued finding that the furnace declares the wrong diffusivity. Both references are the
scenarios' own outputs (`reference_kind: "teacher"`), so these values describe the teacher.
They are not measured material properties. The furnace's later windows still show 12–14 K
error: one global law cannot follow the per-material operators after heating, and the
arbitration selects other methods there. The full record is in the
[lattice handbook](../../AGENTS/engine/lattice/AGENTS.md#neighbour-set-operator-on-the-lamp-and-the-furnace-2026-12-04).

</details>

<details>
<summary>Run a short lamp case and inspect its field output</summary>

```sh
./build/rel/trech run examples/scenarios/lava_lamp/lava_lamp.js \
  --strict-config --param duration_s=30 --param simulation_ticks=10 \
  --output build/rel/out_lamp_field
```

In `trech_hook_emits.jsonl`, look for `tag: "field_evolution"`. Read the initial
`payload.field`, then pick one cell and compare its later values in `payload.methods`
with the chosen method in `payload.selection`. Read the final `payload.summary` to
compare candidate coverage. The short run illustrates the output format. The longer
[recorded study](../../AGENTS/engine/lattice/AGENTS.md#recorded-arbitration-on-the-lava-lamp-default-600-s-2026-11-19)
contains the phase-by-phase results and the compute budget.

</details>

## How selection uses evidence

The comparison is **prequential**. Predict from the evidence accumulated so far, score
against the new reference, then update. One learner per candidate estimates local log
error. The arbiter also tracks a recent global leader and uses the more detailed
per-context policy when its past results justify it. Before evidence separates methods,
the lower median of distinct predictions is used. Candidate failures and abstentions
are recorded. Compare candidates on common cells as well as checking how many cells
each covers. The oracle score uses the best prediction after seeing the answer and
serves as a diagnostic.

After grading, a lattice nudges its scalar toward the reference for the next interval.
It projects fine lattice cells onto each declared cell by overlap volume, then distributes
each reference residual back by that overlap. Aligned grids recover the reference means up
to rounding. If a fine cell straddles the boundary between two declared cells, it can take a
blend of their corrections and leave a residual. [Projection law](formal_laws.md)

<details>
<summary>What changes when there is no reference?</summary>

The selected field becomes the engine's next internal state. A coarser twin can supply
a self-consistency comparison for convection, which measures sensitivity between
discretizations. Scoring against an external reference instead measures agreement with
that reference. To compare across runs, a caller can export learned state and restore
it frozen. The numerical lattices start again from declared field values.
[Warm start and frozen contract](scenario_hooks.md#engine-field-evolution)

</details>

<details>
<summary>Does the lamp or furnace run on the returned field?</summary>

Both companions emit `feeds_back: false`. The lamp grades against its authored carrier
column, and the furnace grades against temperatures produced by its normal operators.
The results show one-step agreement with those teachers. Both declare
`reference_kind: "teacher"`, so the run summary carries `reference_kind: "teacher"`,
`independent_anchor: false` and a `grading_note` saying so. A field graded against an exact
solution declares `"analytic"` instead. The validation companion's
returned field stays outside the scenario state. Automatic discovery of fields from
a declared physical system is tracked in the
[field roadmap](../../AGENTS/engine/lattice/ROADMAP.md#priority-queue).

</details>

## Add a trained model as a candidate

A model trained offline can compete with the built-in methods without changing any scenario.
The engine treats it as a *field surrogate*: a frozen model that reads a cell's drives and
predicts how much the cell changes over the interval.

The contract is about inputs and outputs, not about a material. Inputs are any of the six
context drives (`diffusive_drive`, `exchange_drive`, `load_drive`, `recent_change`,
`field_level`, `exposed_fraction`), which are already divided by the *field span* (the range of
the initial values and exchange targets), plus `interval_s`. The single output is
`d_field_span`, the change divided by that span. Working in span units lets one model serve
fields in kelvin or in concentration alike.

1. **Record rows.** A validation companion passes `options: {record_transitions: true}` on the
   call that creates its field and emits each result's `transitions`, for example
   `ctx.emit("field_transitions", {rows: out.transitions})`. Each row is one cell over one
   graded interval.
2. **Train.** From the run directory:

   ```bash
   cd tools/torch && python -m trech_torch.train_surrogate --runs <run_dir> --source hook_emits --tag field_transitions --expand rows --inputs diffusive_drive,exchange_drive,load_drive,interval_s --outputs d_field_span --out-json field_model.json
   ```

   Add `--linear` for a least-squares model. The JSON carries its training domain.
3. **Give it to the engine.** Set `TRECH_FIELD_MODELS` to the file or to a directory of
   models, then run as usual. The summary lists the model as `surrogate:field_model` with its
   SHA-256 under `field_surrogates`, and files that do not meet the contract under `skipped`
   with the reason.

The arbiter judges the model by evidence like every other candidate. Outside the range of its
training rows the model abstains for that cell instead of extrapolating. For example, a model
trained without loads abstains on a cell that receives one. It learns nothing during a run,
so its errors on a new regime stay. Check its `selected_share`: in the engine test, a
surrogate selected for 0.2 % of cells still lowered the arbitrated error, because before any
evidence the arbiter takes the lower median of the candidates' predictions, and one more
candidate can move that median to another method's prediction
([median prior law](formal_laws.md#the-first-law-pairs)). Compare with a run without the model
before crediting it.

[Input and return schema](scenario_hooks.md#engine-field-evolution) ·
[Emit fields](output_schema.md#engine-field-evolution-emits) ·
[FieldEvolution source](../../src/ml/FieldEvolution.cpp) ·
[Candidate registry](../../src/ml/FieldMethods.cpp) ·
[Numerical verification tests](../../tests/test_lattice_continuum.cpp)
