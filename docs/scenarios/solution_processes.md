# Reusable JS process libraries

Scenarios declare preparation and intent; reusable JS libraries own state, units, process
topology, conservation, stopping conditions and calls to engine operators.

```js
TRECH_INCLUDE("trech_solution_processes.js");
const experiment = TRECH_SOLUTION_PROCESSES.solution({
  water: {parcels: 256}, salt: {formula: "NaCl", parcels: 64},
  parcelAmountMol: 1e-6, temperatureK: 293.15
}).mix().heat({bathTemperatureK: 373.15})
  .evaporate({remainingFraction: 0.05})
  .crystallize({solidFraction: 0.95}).compile();
const process = experiment.create();
// hooks.inputs.recipe = experiment.plan; serialize it in the run's config/hash.
// onEventEnd(ctx): ctx.emit("process_recipe_state", process.step(ctx, 0.1));
```

`water_salt_recipe.js` is the small complete runnable authoring example. It **currently blocks**
on missing models; no salt crystallization trajectory is generated. This replaces hand-written
event schedules with a real operator execution boundary, not a scripted outcome.

## Library responsibilities

`trech_process_runtime.js` is physics-agnostic: detached state snapshots, strict-mode gating,
sequential completion, positive seconds per step, operator reports, blocked stages and validation
before committing a model's proposed state. Rejected proposals do not change recipe state;
inference/RNG already used by an operator remains counted and disclosed in its report.

`trech_solution_processes.js` is the first domain library. It explicitly supports H2O + NaCl,
with equally sized molar parcels and five conserved inventories: liquid/vapour water, original
solid salt, dissolved salt and crystal salt. Temperature uses K. Units and counts must be supplied;
there are no implicit physical concentrations, heat capacities or rates.

`trech_process_operators.js` supplies the common element and spatial-neighbour binding boundary for domain libraries. The
solution library uses it for all four operations, recording `operator_contracts` in its recipe
plan and thus config/hash/provenance. Since 2026-12-03 it binds each one with
`dimensional_check: true` ([below](#checking-model-unit-labels)), so a unit label that does not parse
fails `compile()` instead of surfacing when a model is matched, and the plan also records each
operator's audit as `operator_dimensions`. For example, the heat operator's report declares
`temperature_k` as `K`, each inventory in `parcel` as `1` (a count) and `parcel_amount_mol`
(`mol/parcel`) as `mol`. The library declares no `model_units` yet: no validated solution
response model is bundled, so there is no model IO to check. The bindings accept ordinary per-element JS arrays and
a scalar material kind or a declared per-element kind field; both continuous and integer
operations can cover several elements.

| Process | Engine operation | Contextual operator role | Completion |
| --- | --- | --- | --- |
| mix | `ctx.react` solid → dissolved | `solution_dissolution` | original solid inventory depleted |
| heat | `ctx.evolve` thermal state | `solution_thermal` | within the declared bath-temperature tolerance |
| evaporate | `ctx.react` liquid → vapour | `solution_evaporation` | declared remaining solvent fraction |
| crystallize | `ctx.react` dissolved → crystal | `solution_crystallization` | declared crystal fraction |

All operators use `element_kind: "aqueous_nacl"`. Model registrations belong in ordinary
`config.models`, with the matching role/kind and scale, named IO, measured training domain and
held-out errors. Context contains live ambient Geant4 facts through the normal host, common
`parcel_amount_mol`, and the declared `bath_temperature_k`; state/aux supplies inventories and
temperature. Discrete channels use `hazard_dissolve`, `hazard_evaporate` or `hazard_precipitate`
(or the engine's existing hazard/weight interface). Thermal outputs use `d_temperature_k_dt`
or `set_temperature_k`. The library adds no model weights or synthetic training truth.

Exact H/O/Na/Cl vectors enter every discrete operation. Nonnegative safe integer inventories,
unchanged total salt/water and positive finite temperature are checked before state commit.
No operator selection or inference logic is reimplemented in Studio. Missing/ambiguous operators
or required facts block the stage. Strict mode invokes no operator or RNG. `compile()` seals
the recipe; returned metadata is detached from executable closures.

## Shared operator contracts

A library declares its operation, role/material kind, writable fields (or integer species),
read-only auxiliary arrays, scalar context, explicit units and provenance basis. For example,
this declares an interface to an externally supplied thermal operator; it supplies no heating law:

```js
TRECH_INCLUDE("trech_process_operators.js");
const thermal = TRECH_PROCESS_OPERATORS.bind({
  id: "thermal_preparation", operation: "evolve",
  operator_role: "thermal_preparation", element_kind: "declared_material",
  fields: [{name: "temperature_k", unit: "K", min: 0}],
  aux: [{name: "mass_kg", unit: "kg", min: 0}],
  context: [{name: "bath_temperature_k", unit: "K", min: 0}],
  provenance: {basis: "Engine inference; response model validation required"}
});
// Save thermal.contract with the domain plan in hooks.inputs.
// Within a predictive hook, on a runtime-owned draft:
const report = thermal.advance(ctx, draft, dtSeconds, {bath_temperature_k: 373.15});
```

`operation: "react"` instead declares `species: [{name,unit,...}]`, `channels` and
`conservation` in the existing engine topology format. Names must be unique, state and aux
disjoint, and arrays nonempty, finite and equal-length. Species, deltas, coefficients and
conservation arithmetic must fit exact JS safe integers. Topologies must conserve every declared
vector; discrete proposals must preserve each element's totals. Optional `min`/`max` bounds
apply before and after execution. Domain libraries still own their stronger invariants and
completion conditions; the solution library also requires strictly positive temperature.

Units and provenance are explicit **declarations**. Optional `model_units` checks label agreement
as described below; no unit conversion or dimensional analysis is supplied, and authored provenance
is not evidence of particle-derived training. Required declared context must be supplied:
missing values block before invocation, finite zero is retained and
undeclared extra values are not forwarded. Ambient Geant4 facts still enter through the engine;
they need not be copied into authored context. Auxiliary arrays are copied and never committed.
Writable arrays are copied, checked and replaced in the draft only on acceptance. Each returned
`contract` is detached from executable closures, so edits require a new binding.

Bound reports have `{ran, accepted, contract_id, error, engine}`. `engine` retains the ordinary
unmodified operator report, including selection, trace, inference/draw counts and trust metadata.
`ran` preserves the engine's execution verdict, while `accepted` records state acceptance;
an invalid proposal can have `ran:true, accepted:false`. Inference and RNG cannot be rolled back.

### Per-element material kinds

A shared binding can read each element's current kind from a declared state field instead of
using a scalar `element_kind`:

```js
const thermal = TRECH_PROCESS_OPERATORS.bind({
  id: "thermal", operation: "evolve", operator_role: "thermal_preparation",
  element_kinds: {field: "material_kind", allowed: ["material_a", "material_b"]},
  fields: [{name: "temperature_k", unit: "K", min: 0}],
  context: [{name: "bath_temperature_k", unit: "K", min: 0}],
  provenance: {basis: "Authored interface; supplied material responses require validation"}
});
const state = {temperature_k: [293.15, 303.15], material_kind: ["material_a", "material_b"]};
const report = thermal.advance(ctx, state, dtSeconds, {bath_temperature_k: 373.15});
```

Declare exactly one of scalar `element_kind` or `element_kinds: {field, allowed}`. The allowed
set must be nonempty and unique, with nonblank strings and no embedded NULs. The kind field must
be distinct from numeric state, auxiliary
and context names. Its array must match the numeric element count, have no holes and contain only
allowed strings. Invalid arrays return `invalid_binding` before catalog/operator calls.

The binding copies the kind array on every call. A domain stage may change assignments between
calls; the next invocation selects using the new kinds. Numeric proposals never commit changes to
the kind field. All kinds currently share the same numeric declarations, topology and expected
model IO; kind dispatch supplies no material-transition law or transport. Explicit spatial-neighbour
bindings are described below.

These calls set C++ `require_complete_selection: true`. Missing or ambiguous operator selection
for any active kind blocks the batch before inference, state writes or reaction sequence allocation.
The bound report returns `operator_blocked` and retains the engine's `incomplete_selection` reason
and per-kind selection groups. The process runtime preserves its state and clock. Ordinary raw
engine calls retain partial execution unless they explicitly enable that gate.

Selection completeness does not certify input availability within selected model stages or physical
validity. Missing intermediate inputs can still skip stages under the normal engine contract;
domain libraries remain responsible for stronger proposal and completion invariants.

With artifact pins, the complete loaded role/kind group is the union over **all allowed kinds**,
including currently inactive ones. Pins do not themselves guarantee that every kind has an operator.
With `model_units`, each allowed kind must have a loaded group whose IO union separately matches
the common expected labels. A missing inactive group's metadata also blocks. This conservative
check prevents one material's metadata from hiding a missing or incompatible response in another.
Observed artifacts retain globally unique model names and loaded content IDs as usual.

### Spatial neighbour bindings

`operation: "interact"` binds the engine's learned pair operator to explicit x/y/z state
arrays. This example declares an exchange interface, with no supplied response law:

```js
const exchange = TRECH_PROCESS_OPERATORS.bind({
  id: "local_exchange", operation: "interact", operator_role: "local_exchange",
  element_kinds: {field: "material_kind", allowed: ["material_a", "material_b"]},
  fields: [{name: "energy_j", unit: "J", symmetry: "antisymmetric"}],
  aux: [{name: "mass_kg", unit: "kg", min: 0}],
  spatial: {axes: {x: "x_m", y: "y_m", z: "z_m"}, unit: "m", cutoff: 0.001,
    max_pairs: 100000},
  provenance: {basis: "Declared exchange interface; response validation required"}
});
// draft contains equal-length energy_j, mass_kg, x_m, y_m, z_m, material_kind arrays.
// Record exchange.contract in hooks.inputs; call within a predictive process stage:
const report = exchange.advance(ctx, draft, dtSeconds);
```

All three axes are mandatory, distinct, finite arrays with the numeric element count.
Coordinate names must be separate from writable, auxiliary, context and kind fields. Positions,
auxiliary arrays and kinds are detached on every call and never committed by this binding.
Coordinates may change between calls through authored state preparation; no advection or moving
interface law is supplied. The positive finite cutoff uses the declared coordinate unit;
optional `max_pairs` is a positive safe integer. Absent limits leave the engine search unbounded.
Each writable field requires explicit `antisymmetric` or `symmetric` symmetry.

The C++ engine enumerates neighbours using all three coordinates, in canonical index order,
and owns model selection, ambient particle facts, pair contributions and inference accounting.
Per-element material kinds select canonical unordered combinations (`material_a|material_b`).
Member kind names cannot contain `|` or unpaired Unicode surrogates. Scalar `element_kind`
retains the raw engine's single operator-kind identifier semantics. Pair kind ordering matches
the C++ UTF-8 comparison, including supplementary Unicode characters.

Every spatial binding enables `require_complete_selection`. With per-element kinds, the C++
gate conservatively checks **all combinations of kinds present in the call**, even when no such
pair lies within the cutoff. Missing or ambiguous selections block before inference and writes.
Optional pins cover the complete loaded group union over all combinations of **allowed** kinds.
Unit checks require each allowed combination's loaded IO union separately, including inactive
combinations; one material's metadata cannot supply another's missing response. Selection
completeness does not certify stage input readiness; skipped inputs remain visible in engine traces.

`model_units` checks member inputs using `a_<field>` / `b_<field>` for writable and auxiliary
declarations. Geometry inputs `r`, `dx`, `dy`, `dz` must use the spatial unit, `ux`, `uy`, `uz`
use `1`, and `dt` uses `s`. Derivative/increment output units remain explicit authored labels.
No coordinate conversion or dimensional analysis is performed.

Bounds, finite proposals and ordinary process commit checks still apply. An executed proposal
from a budget-truncated neighbour search returns `invalid_proposal`, `ran:true`, `accepted:false`: state and the process
clock are not committed, and the original trace/counts disclose inference already performed.
An empty neighbourhood (a well-formed call with no pair inside the cutoff) makes the engine
return `ran:false` with `blockedReason: "no_pairs"`. By default (`spatial.empty_neighbourhood:
"block"`) the step stays blocked with `operator_blocked`. A contract may instead declare
`empty_neighbourhood: "complete"`: only that explicit engine verdict, after a complete selection,
an untruncated search and zero inference, then returns `{ran:false, accepted:true,
no_op:"empty_neighbourhood"}`. `TRECH_PROCESS_RUNTIME` commits the unchanged state, advances the
clock by `dt` and reports `no_op`. Whether "no neighbours" means "nothing happens" is a domain
declaration, never an engine inference; persistent topology is not covered.

Scalar-kind `evolve`/`react` bindings have the same choice for an **empty population** (every
state array has zero elements, e.g. after a phase is fully consumed). By default
(`empty_population: "block"`) zero-element arrays are an `invalid_binding`. With
`empty_population: "complete"` the binding asks the engine with
`report_empty_population: true` and `require_complete_selection: true`; only the engine's
`{ran:false, blockedReason:"no_elements", inferenceCount:0, drawCount:0}` verdict with a
`selected` operator returns `{ran:false, accepted:true, no_op:"empty_population"}`, which the
runtime commits like the empty-neighbourhood no-op. An unavailable or ambiguous operator still
blocks. No draw or `react` call-sequence index is consumed, so later stochastic calls replay
unchanged. Spatial and per-element-kind (`element_kinds`) bindings reject the declaration.
Antisymmetry enforces opposite pair contributions before bounds; clipping, floating-point sums
and a physically inappropriate response can still defeat a domain's global conservation law.
Domain validation remains necessary. Persistent links and pair-owned state are not supported by
this binding; raw `ctx.interact` retains those capabilities and optional partial execution.

Raw C++ `ctx.interact` also rejects supplied positions unless all x/y/z arrays exactly cover
the elements with finite numbers; absent axes never become synthetic zero coordinates. Array
and Float64Array positions are supported. Omit positions entirely for link-only calls without
geometry inputs. Strict calls still return before parsing or inference.

### Pinning loaded model artifacts

Optional `model_artifacts` pins the complete **loaded** catalog group with the contract's exact
role and material kind. Each pin declares a model name and an algorithm-qualified byte identity:

```js
const pinned = TRECH_PROCESS_OPERATORS.bind({
  ...thermal.contract,
  model_artifacts: [{name: "thermal_model", content_id: "fnv1a64:0123456789abcdef"}]
}); // Illustrative ID only: use the fingerprint of the reviewed artifact.
// Save pinned.contract in hooks.inputs with the process plan.
```

The engine computes `fnv1a64:<16 lowercase hex digits>` from the exact bytes consumed by the
loader, once at load time. It also computes `sha256` (64 lowercase hex digits) and `size_bytes`
from those same bytes. To pin the cryptographic digest, use
`{name: artifact.name, content_id: "sha256:" + artifact.sha256}` from the reviewed catalog entry.
FNV and SHA-256 pins may coexist in a contract; a SHA-256 pin never falls back to FNV if its digest
is absent. Identical bytes at different paths have the same ID; whitespace
changes count. Replacing a file does not change the active model's ID or weights; a fresh load
sees the new bytes. Unloaded/failed artifacts have `content_id:null` in the catalog. JSON must
parse as one complete artifact. Catalog reads never reopen model paths.

Before invoking an operator, pinned bindings require an engine catalog and compare all loaded
models with the declared role/kind against the pins. Missing, changed, renamed or additional
matching models block before inference/RNG and leave state/clock untouched. Unloaded or unrelated
declarations do not join that group. The check is deliberately conservative: even a matching
loaded model currently missing context must be pinned. The binding does not narrow the model
list or override engine selection; required context/inputs, dependency ordering and runtime trust
checks still belong to C++. A matching fingerprint does not guarantee that the operator can run.

After a catalog check, bound reports include detached `artifacts: [{name,content_id,sha256}]` with the
observed matching group, including on a mismatch or subsequent engine rejection. Strict mode
returns before catalog access; contracts without pins do not read the catalog. Pin definitions
and returned metadata remain detached from execution closures.

FNV remains noncryptographic; SHA-256 provides a cryptographic byte digest. Neither is an
authenticity/signature, unit-compatibility or physical-validation proof.
Authored pins enter config/hash only when the domain plan includes the contract in `hooks.inputs`;
actual artifacts enter emitted reports when the caller records them. Independently, GeantRunner
records a name-sorted [`model_artifacts`](../engine/output_schema.md#scenario-model-artifact-manifest) snapshot
of all scenario-registry models in both provenance phases and run-end scores. This includes failed
loads and point/cascade models without operators, and never reopens paths to reconstruct identities.
No-model runs omit the manifest; config hashes remain unchanged. Separate stratifier/optics loaders
are recorded in an optional `loaders` list with explicit failed/strict/disabled states; process pins
still apply only to registry operators. Artifact signatures remain unavailable. Optional Torch loading uses the same snapshot,
now exercised by the conditional C++ backend gate. Raw `.pt` modules have no named IO/unit metadata
for these generic process bindings; use portable named-IO JSON. Synthetic backend checks do not
validate any physical response.

### Checking model unit labels

Portable JSON models may carry `feature_units`, using complete maps of their natural named
inputs and decoded outputs. For example, a thermal response artifact with one forcing input
and one temperature-rate output can declare:

```json
{
  "feature_units": {
    "inputs": {"forcing": "K/s"},
    "outputs": {"d_temperature_k_dt": "K/s"}
  }
}
```

Both maps must contain exactly the model's IO names, with nonblank string labels and no extra
features. Null, partial, extra or nonstring declarations fail C++ model loading; absence preserves
legacy loading with unknown units. Metadata is loaded with the weights and fingerprinted in the
same byte snapshot. Catalog entries expose detached `feature_units`, or null when unavailable.
Unannotated TorchScript artifacts also have unknown units.

A process opts into checks by declaring the expected IO union for its complete loaded role/kind
group, including intermediate and ambient feature names:

```js
const checked = TRECH_PROCESS_OPERATORS.bind({
  id: "thermal", operation: "evolve", operator_role: "thermal", element_kind: "declared_material",
  fields: [{name: "temperature_k", unit: "K"}],
  context: [{name: "forcing", unit: "K/s"}],
  model_units: {
    inputs: {forcing: "K/s"},
    outputs: {d_temperature_k_dt: "K/s"}
  },
  provenance: {basis: "Authored interface; response validation required"}
});
```

Each loaded model must have complete unit metadata, every feature must match an expected label,
and every expected feature must appear in the group's IO union. Every occurrence of an intermediate
uses the same label. Expected labels overlapping state, auxiliary or context names must match those
declarations; `dt` uses `s`. These checks do not reproduce engine selection or prove that inputs are
available. Even a loaded model currently excluded by contextual selection must pass the check.

Labels compare exactly, including whitespace. Use `1` to declare dimensionless values; an absent
label never means dimensionless. Matching labels do not prove physical correctness, training
origin or measured errors, and the runtime check never converts values or inspects unit
conventions of ambient Geant4 facts.

`TRECH_PROCESS_OPERATORS.units` reads labels as products of SI symbols with prefixes and integer
powers (`m^2`, `m2`, `cm³`, `s^-1`), dividing left to right (`mol/L/s` = mol L⁻¹ s⁻¹). It
knows the SI base and named derived units, `L`, `M` (molar), `eV`, `bar`, `atm`, `u`/`Da`,
`cal`, `b`, `min`/`h`/`d`, `deg`/`rad`, `%`, `angstrom` and dimensionless counted nouns
(`parcels`, `photons`, `events`, ...). `parse(label)` returns `{scale, dims, dimension}`;
`compatible(a, b)`, `factor(from, to)` and `convert(value, from, to)` are multiplicative and
throw on a dimension mismatch. Affine temperatures (`degC`, `degF`) and unknown symbols throw.

```js
const heat = TRECH_PROCESS_OPERATORS.bind({...definition, dimensional_check: true,
  fields: [{name: "temperature_k", unit: "K"}],
  model_units: {inputs: {forcing: "K/s"}, outputs: {d_temperature_k_dt: "K/s"}}});
heat.dimensions;   // {schema: "trech_process_dimensions_v1", declared: {...}, checks: [...]}
```

With `dimensional_check: true`, bind parses every declared state/aux/context/coordinate and
model IO label and requires `d_<field>_dt` = unit(field)/s and `set_<field>` = unit(field) in
both dimension and scale, and `hazard_<channel>` = 1/s for a declared channel; `K/min` for a
kelvin field fails because the engine integrates with `dt` in seconds. Other outputs are only
parsed. The flag is opt-in: without it no label is parsed and the bound contract is unchanged.

### Coupled sensible and latent energy (`energy_balance`)

A continuous binding (`evolve`, or `interact` over a spatial population) may declare how its
state changes cost energy. Each term pairs a state field with a per-element aux quantity, the
energy per unit of that field, so the enthalpy change of element *i* is
ΔH = Σ per_unit[i] × Δfield[i]. A field in kelvin with a heat capacity in `J/K` is a sensible
term; a melt fraction (`1`) with a latent heat in `J` is a latent term. After the engine operator
proposes the step, and before anything is committed, the binding checks that ΔH equals the
declared `source` × dt. The source is a context power (`W`), delivered per element
(`scope: "element"`, the default for `evolve`) or to the whole population (`scope: "total"`, the
only scope for a spatial binding, where pair exchange moves energy between members).

```js
const melt = TRECH_PROCESS_OPERATORS.bind({...definition,
  fields: [{name: "temperature_k", unit: "K"}, {name: "melt_fraction", unit: "1", min: 0, max: 1}],
  aux: [{name: "heat_capacity", unit: "J/K"}, {name: "latent_heat", unit: "kJ"}],
  context: [{name: "heating_w", unit: "W"}],
  energy_balance: {unit: "J", source: "heating_w",
    terms: [{field: "temperature_k", per_unit: "heat_capacity"},
            {field: "melt_fraction", per_unit: "latent_heat"}]}});
```

Example: a parcel with 50 J/K and 10 kJ of latent heat that the operator cools by 2 K while it
melts 1% more in one second balances with no source (−100 J + 100 J). If the operator melts
2% instead, the step needs 100 W more. Without a 100 W `heating_w` the step is refused
with `energy_imbalance`, and the state and clock are left as they were. The check allows
`absolute_tolerance` (in `unit`, default 0) plus `relative_tolerance` (default 10⁻⁹) of the
gross exchange Σ|term| or the supplied energy, whichever is larger. Labels must parse. Each term's
field unit × aux unit must be an energy, and the source unit × s too; scale prefixes (`kJ`) are
converted by their factor. Bind fails on a missing field or aux, a source that is not a power, a
discrete `react` binding, or an element scope on a spatial binding. An accepted result carries
`energy: {scope, unit, max_residual, gross_exchange}`, and the bound object carries the
resolved `energy` audit.

The `source` may also name a declared aux array of power (`W`), one value per element
(2026-12-08). With `scope: "element"` each element balances against its own power; with
`scope: "total"` the population balances against their sum. This is how the heat a reaction
releases reaches a thermal binding (below). A spatial binding still takes only a context source.

#### Moving energy between elements (`capacity` on `interact` bindings)

A pair operator that exchanges *temperature* with opposite signs keeps the sum of
temperatures. That is not energy when the two cells hold different heat capacities: if a
10 J/K cell cools by 1 K and a 1000 J/K cell warms by 1 K, 990 J appeared from nowhere, and a
total-scope `energy_balance` refuses the step (2026-12-16). Declare instead what the pair
actually exchanges. An antisymmetric field of an `interact` binding may name its `capacity`, a
declared aux array (heat capacity for a temperature, volume for a concentration):

```js
const conduct = TRECH_PROCESS_OPERATORS.bind({id: "conduct", operation: "interact",
  operator_role: "conduct", element_kind: "cell",
  fields: [{name: "temperature_k", unit: "K", min: 0, symmetry: "antisymmetric",
            capacity: "heat_capacity"}],
  aux: [{name: "heat_capacity", unit: "J/K", min: 0}],
  spatial: {axes: {x: "x", y: "y", z: "z"}, unit: "m", cutoff: 1.5},
  provenance: {basis: "..."},
  energy_balance: {unit: "J", terms: [{field: "temperature_k", per_unit: "heat_capacity"}]}});
```

The operator's `d_temperature_k_dt` output is then a heat flow in watts. The engine adds it to one
member and subtracts it from the other, and each member divides its own net heat by its own heat
capacity. Example: three cells in a row at 400, 300 and 350 K with 10, 1000 and 50 J/K, a
2 W/K pair conductance and dt = 0.25 s move 75 J into the middle cell and end at 395, 300.075
and 349.5 K; their total energy is unchanged. The accepted step reports
`energy.transported` (75 J: each joule leaves one cell and enters another), and the bound
audit marks the term `carried: true`. With `dimensional_check: true` the rate output must be in
unit(capacity) × unit(field)/s (`W` or `J/s` here, not `K/s`). Bind fails on a capacity that is not
a declared aux array, on a shared (symmetric) field, on a capacity declared negative, and on any
binding but `interact`; a zero or negative capacity on some element is `invalid_binding` before
the engine runs. The same declaration moves solute: a concentration in `mol/L` with a volume in
`L` keeps the amount of solute between cells of different size.

#### Reaction enthalpy on `react` bindings

A discrete `react` binding declares the energy each channel firing absorbs instead of terms
(2026-12-08). *Reaction enthalpy* is that energy: positive when the reaction takes energy in
(endothermic, such as splitting water), negative when it gives energy out (exothermic, such as
burning hydrogen). Each channel names a per-element aux array in an energy unit, so a cell that
represents more molecules can carry a larger value:

```js
const cells = TRECH_PROCESS_OPERATORS.bind({...reactionDefinition,
  aux: [{name: "h_split", unit: "J"}, {name: "h_burn", unit: "J"}],
  context: [{name: "power_w", unit: "W"}],
  energy_balance: {unit: "J", source: "power_w",
    channels: [{channel: "split", enthalpy: "h_split"},
               {channel: "burn", enthalpy: "h_burn"}]}});
```

The engine fires at most one channel per element per call. Since 2026-12-09 the binding asks
`ctx.react` to name it (`report_channels: true`), books the named channel's enthalpy, and checks
that the element changed by exactly that channel's delta. An engine report that names no channel
(an older or a test engine) falls back to recognising the channel from the element's integer
change. An accepted step reports `energy: {scope, unit, absorbed, net_absorbed, uptake, released,
per_channel, supplied, max_excess, attribution}`, where `attribution` is `"engine"` or
`"delta"`: `absorbed` lists the energy each element took in (negative when it released
energy), and `per_channel` counts the firings of each channel and their energy. With a `source`,
energy that endothermic firings absorb must be paid for. An element (or the population, with
`scope: "total"`) that absorbs more than `source` × dt plus the tolerance is refused as
`energy_imbalance` and nothing is committed. Exothermic heat is not checked against anything:
it is reported for the caller to hand on.

Example: three cells with 500 J per split and −480 J per burn. If the engine splits in cell 0
and burns in cell 1, the step reports `absorbed: [500, -480, 0]`, net 20 J. With a 300 W
per-element source and dt = 1 s, cell 0 is 200 J short and the step is refused; with dt = 2 s
it is accepted. With `scope: "total"` the burn pays most of the split, so 20 W is enough.

To couple the two, pass `-absorbed[i] / dt` as a per-element aux power to a thermal binding
whose `energy_balance.source` names that aux array. The thermal step is then accepted only if
the operator's temperature change carries exactly the heat the reaction released.

Bind fails when a channel has no enthalpy, an enthalpy names an undeclared channel or aux array
or is not an energy, a channel appears twice, or a channel changes no species. Two channels with
the same change may carry different enthalpies (since 2026-12-09), for example one reaction
written as two channels that release different heat because they pass through different
intermediates: the engine names which one fired. These steps are refused as `invalid_proposal`:

- an element changed by something other than its named channel's delta, or changed while the
  engine named no channel for it, or the engine named a channel the binding did not declare;
- under the delta fallback, an element change that matches no declared channel, or one shared by
  two channels with different enthalpies (they cannot be told apart from the change alone).

The accounting has a Lean statement, `Trech.Methods.ReactionEnergy`: the energy the delta
fallback books is the fired channel's enthalpy, the same as the named path books, and a coupled reaction and thermal step keeps
the total energy within the summed tolerances ([formal laws](../engine/formal_laws.md)).

These are accounting contracts over declared quantities. They supply no thermal, phase-change or
reaction law and do not move heat between elements, and no scenario declares them yet.

Missing catalog access returns `catalog_unavailable`. An empty loaded group or missing/incomplete
model unit metadata returns `unit_metadata_missing`; differing labels or missing/extra expected IO
returns `unit_mismatch`. All block before inference/RNG and preserve state/clock. After a catalog
read, reports retain observed artifact identities, including on failure. Unit checks compose with
`model_artifacts` pins, which run first, and neither checked contracts nor returned metadata alias
their execution closures. Record the contract in `hooks.inputs` as usual. Strict mode reads no
catalog; bindings without units or pins retain their prior path and never read it.

| Error code | Runtime status | State/clock committed? |
| --- | --- | --- |
| `strict_disabled` | `strict_disabled` (runtime gate) | no operator call, no commit |
| `operator_unavailable`, `missing_context`, `operator_blocked` | `blocked` | no |
| `catalog_unavailable`, `artifact_mismatch` | `blocked` | no operator call, no commit |
| `unit_metadata_missing`, `unit_mismatch` | `blocked` | no operator call, no commit |
| `invalid_context`, `invalid_binding` | `rejected` | no operator call, no commit |
| `invalid_proposal` | `rejected` | no; raw engine report retained |
| `energy_imbalance` | `rejected` | no; raw engine report retained |
| `operator_exception` | `rejected` | no; error text retained, run-level accounting remains authoritative |

Invalid contract definitions and nonpositive/nonfinite `dt` throw authoring errors. Exceptions from
engine invocation become `operator_exception`; they do not supply a fallback result. The generic
runtime keeps its existing state-validation step after a binding accepts its draft.

The C++ [read-only operator catalog](../engine/scenario_hooks.md#read-only-operator-catalog) exposes loaded
IO, role/kind, authored paths and carried training/held-out metadata. It works in strict mode and
does not invoke selection, inference or RNG. Missing artifacts stay visible as unloaded, and
missing metrics stay absent rather than becoming perfect zero errors. Catalog presence alone
cannot prove a process will run or that its response is physically valid.

`test_process_operators.cpp` checks the shared contracts with synthetic continuous/discrete maps
through the actual QuickJS/C++ host, two material kinds, strict/predictive catalog parity, metric
absence/presence, state rollback, auxiliary isolation and replay. The fixture metrics and model
outputs are test data, not kinetic validation.
The same host tests cover relative-path byte identity, replacement vs fresh load, pinned
continuous/discrete execution, strict gating and identical stochastic results with/without
rejected pin checks. Loader tests cover path-independent IDs, byte changes and failed-reload reset.
Unit tests cover malformed/absent metadata, loaded snapshot/reload behavior, v2 decoded-output labels,
multistage IO unions, contract/catalog detachment, pins combined with unit checks, strict gating and
continuous/discrete calls with identical stochastic results with/without rejected unit checks.
`test_process_materials.cpp` adds changed-kind dispatch, distinct per-kind hazards, detached kind
arrays, cross-kind proposal rollback, per-kind unit unions, complete-group pins and pre-inference
selection gates. Rejected checks preserve the next reaction's sequence and exact stochastic replay;
raw continuous/discrete partial-selection behavior remains covered. These are synthetic interfaces,
not calibrated material-response tests.
`test_process_spatial.cpp` exercises synthetic 3D neighbour exchange through the actual host:
z-dependent geometry, dynamic cross-material dispatch, complete-selection gates, whole-pair-group
pins/units, read-only isolation, invalid/truncated proposal rollback, strict mode and exact replay.
These are execution-contract checks, not validation of heat or mass transport.

## What still needs implementation

This is orchestration, not a new phase-change model. No validated dissolution, energy transport,
evaporation or crystallization model is bundled. Heating is sequential thermal preparation.
A binding can now refuse a step whose sensible and latent energy do not balance, or a reaction
step whose endothermic firings exceed the declared power, and pass reaction heat to a thermal
binding (`energy_balance`). A pair binding can move energy or solute between elements of unequal
capacity and keep the total (`capacity`), but only synthetic maps have exercised it: no trained
transport operator emits such a flow, and no recipe declares either contract. Single-channel integer
transitions are bounded to the existing one-transition-per-element/call contract, not a calibrated
macroscopic rate. Spatial cells, diffusion/advection, interfaces, simultaneous coupled processes,
nucleation and reversible growth/dissolution require additional process/operator support.
Additional domain families, parallel/coupled scheduling, persistent-link/pair-state bindings, per-kind numeric/IO schemas,
dimensional analysis/unit conversions, process pins for separate stratifier/optics loaders and
artifact signatures remain open. Shared binding infrastructure does not establish transferable
physical response across materials.

Microscope-like crystallization needs recorded 3D liquid/solute fields, nucleation sites and
moving crystal/liquid interfaces with conserved material exchange. Inventory counts cannot
supply those positions or surface shapes. The recipe reports `spatial_state_available:false`;
it deliberately emits no replacement ball trajectories. The older lattice example now emits inventory diagnostics only; its tray animation is retired.
Optional C++-inspected external interface recordings replay supplied triangles on a physical clock,
without claiming that format inspection verifies accuracy; no calibrated data is bundled.

The current airflow example evolves a genuine 3D independent Euler comparison with x/y/z
momentum and fluxes. Recorded pressure/temperature/density grids carry JS-authored camera,
section, surface and transparent-volume controls. External accuracy/convergence and a learned
particle-derived aerodynamic lift remain open. Representation remains separate from physical
validity; see [the reference contract](process_references.md).
