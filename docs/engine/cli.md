# CLI and live lab

[Documentation home](../README.md) · [Engine index](README.md) · [Build](../build.md) · [First run](../first_run.md)

Run `./build/dev/trech --help` for the options supported by the local executable.
Use paths relative to the repository root in the examples below.

| Command | Purpose |
| --- | --- |
| `trech inspect experiment.js` | Evaluate JS authoring and report its config, typed parameters and sources. |
| `trech run experiment.js --output dir` | Run an experiment and write its records. |
| `trech lab --config config.json` | Keep a session open and issue JSON Lines commands. |
| `trech lab experiment.js` | The same live session driven by a JavaScript scenario, whose hooks can be re-tuned between batches. |
| `trech budget` | Report host compute budget and model capacity. |
| `trech engines` | Report, as JSON, the JavaScript engines this binary can run scenarios on and the default one. |
| `trech arch job.json` | Run the [architecture search workflow](../inference/evolvo_architectures.md). |

Use `--param name=<json>` repeatedly for declared values in `run`, `inspect` or a
scenario-backed `lab`.
Quote JSON strings for your shell, for example `--param 'material="urea"'`.
`--strict-config` refuses unknown keys. `--events` and `--seed` override the
requested event count and random seed in `run`. `--viz` captures optical trajectories
and `--viz-all` also captures non-optical trajectories. `run` also supports a Geant4
`--macro` or interactive `--ui` when the corresponding Geant4 support is available.
Use a separate `--output` directory per run to make comparisons easy.

`--trace <level>[:<categories>]` (`run`, `lab` and `arch`) turns on the observation-only
[engine trace](engine_trace.md). The levels are `summary`, `info`, `debug` and `trace`. The
trace writes `<output>/trech_trace.jsonl`, or the file named by `--trace-file`, and prints an
attribution summary on stderr at the end. `--trace-stderr` also prints every record. The
`TRECH_TRACE`, `TRECH_TRACE_FILE` and `TRECH_TRACE_STDERR` environment variables do the same
thing when no flag is given. Tracing never changes results or config hashes.

`--formal-audit <file>` names a Lean audit report written by
`python3 scripts/check_lean_laws.py --report <file>`. When a run performs law checks (see
[formal laws in run outputs](formal_laws.md#law-checks-in-run-outputs)), its provenance copies the
report's Lean identity and says whether the report matches the laws this binary was built with.
`TRECH_FORMAL_AUDIT` does the same when the flag is not given. The run never starts Lean, and
the option changes no result and no config hash.

After a successful run that loaded a checkpoint from a `trech-ml` model store, the engine appends
one line to that store's usage journal (`<store>/usage.jsonl`), so the store counts the run as a
use. It finds the store from the model file's location, or from `TRECH_MODEL_STORE`. Set
`TRECH_MODEL_USAGE=0` to turn this off. The journal is outside the run's output directory and
changes no result ([model usage](../inference/ml_models.md)).

`TRECH_FIELD_MODELS` names offline-trained field surrogates: a list of model files or
directories, separated by `:` (`;` on Windows). Each model that meets the contract becomes a
candidate method in every `ctx.evolveField` field of the run. Unlike the variables above, it
can change predictive results, and the config hash does not record it. The field summary lists
what it loaded, by SHA-256, under `field_surrogates`, so state it next to any recorded figure
([guide](field_evolution.md#add-a-trained-model-as-a-candidate)).

`--js-engine quickjs|v8` picks the JavaScript engine for every command (`run`, `inspect`, `lab`).
Without it, the `TRECH_JS_ENGINE` environment variable decides, then the build default (QuickJS).
V8 is available only in a binary built with `-DTRECH_ENABLE_V8=ON`; asking for it elsewhere fails
with a message naming that option. Both engines run the same host code and the same
deterministic `Math`, so a scenario writes the same files on either; V8 compiles hot hook
JavaScript to machine code and runs JavaScript-heavy hooks several times faster. See the
[V8 backend guide](v8.md) for building, the one script restriction (`**`) and measurements.

```sh
./build/v8/trech run examples/scenarios/h2o_bulk_water/h2o_bulk_water.js --js-engine v8 --output build/v8/out_water
```

## Strict and predictive runs

Set `determinism.mode` in the JavaScript configuration or the lab JSON. Some bundles
expose a typed `mode` parameter. Use `inspect` to see the controls for the chosen
bundle.

| Mode | Behaviour |
| --- | --- |
| `strict` (default) | Fixed-work replay with model inference disabled. Use one worker for callbacks that accumulate JavaScript state across events. |
| `predictive` | Enables configured model paths and logs the inference and artifact provenance. The batch CLI can use a soft `--time-budget` that stops at complete event boundaries. |

In either mode, `--precision-target <r>` stops a batch run once the per-event deposit mean has a relative standard error of at most r (serial; see [the precision target](adaptive_precision.md#statistical-precision-target)). `--precision-volume <name>` makes it watch one `scoreEdep` volume's per-event deposit instead ([watching one scored volume](adaptive_precision.md#watching-one-scored-volume)). `--precision-tally <name>` makes it watch `primaries_transmitted_fraction` or `primaries_uncollided_fraction` instead ([watching the transmitted fraction](adaptive_precision.md#watching-the-transmitted-fraction)), or, with `--precision-volume`, `volume_hit_fraction`: the share of events that deposit anything in that volume ([watching how often a volume is hit](adaptive_precision.md#watching-how-often-a-volume-is-hit)).

`--refinement` changes supported scenario precision axes. See
[work budgets and refinement](adaptive_precision.md), the
[hook API](scenario_hooks.md#determinism-modes) and
[recorded output fields](output_schema.md).

## Live lab

The lab reads one JSON object per line from stdin or `--commands`. Try the bundled
[initial config](../../examples/lab/realtime_lab_bootstrap.json) and
[command stream](../../examples/lab/realtime_lab_commands.jsonl).

```sh
./build/dev/trech lab --config examples/lab/realtime_lab_bootstrap.json \
  --commands examples/lab/realtime_lab_commands.jsonl --output build/dev/out_lab
```

| Action | Use |
| --- | --- |
| `{"action":"patch","patch":{...}}` | Merge and validate the patch. Null values remove fields and restore defaults. |
| `{"action":"simulate"}` | Run a batch with the timing planner's event count. |
| `{"action":"simulate","events":5,"seed":42}` | Override the event count or seed for this simulation command. |
| `{"action":"snapshot"}` | Print the canonical config and timing/precision state. |
| `{"action":"help"}` / `{"action":"quit"}` | List actions or close the session. |

The first batch initializes Geant4. Compatible batches reuse its kernel. Live
changes to event count, seed and planner settings are allowed. Changes to
kernel-bound geometry, beam, physics, scoring or output state require a new
session. Use `achieved_hz` when describing actual batch rate.

### Scenario-backed lab: re-tune hooks between batches

Start the lab with a scenario instead of `--config` and its JavaScript hooks run in every
batch. Two more actions then re-evaluate the scenario between batches, on the same
initialized Geant4 kernel:

| Action | Use |
| --- | --- |
| `{"action":"params","values":{"name":<json>}}` | Change declared [`TRECH_VALUE`](scenario_hooks.md#typed-authoring-values)s and re-evaluate the scenario. `null` restores a value's default. Values accumulate across commands. |
| `{"action":"reload"}` | Re-read the scenario and its includes from disk, for example after editing a hook. |

Add `--watch` and you don't need to send `reload` at all. Before each batch, the lab checks
the files the active script read: the entry, its `TRECH_INCLUDE`s and its `TRECH_READ_JSON`
data files. If any of them now has different bytes, or is gone, the lab re-evaluates the
scenario first, with the same all-or-nothing rules as `reload`. Saving a file without changing
it is no edit, so hook state survives. A refused watched edit prints
`lab error: watched edit refused, the previous script stays active: …` once for that on-disk
state. The batch, and later ones, still run on the previous script, even from a command file.
Edit the file again to try once more.

```sh
./build/dev/trech lab examples/lab/live_hook_tuning.js --watch --output build/dev/out_live_lab
```

For example, type `{"action":"simulate","events":20}`, change the threshold's `default: 0.5`
to `0.15` in the file, save, and simulate again: the second `deposit_tally` reports
`"threshold_mev":0.15` from script generation 2, with trigger `watch`. Studio's live lab
(**Run ▸ Start live lab**) runs this mode for you; see the
[Studio guide](../../studio/README.md#live-lab).

Try the bundled [live tuning scenario](../../examples/lab/live_hook_tuning.js) with its
[command stream](../../examples/lab/live_hook_tuning_commands.jsonl):

```sh
./build/dev/trech lab examples/lab/live_hook_tuning.js \
  --commands examples/lab/live_hook_tuning_commands.jsonl --output build/dev/out_live_lab
```

It runs three 200-event batches with the same seed. Geant4 therefore transports the same
events each time, and only the hook-layer threshold changes: the `deposit_tally` emits report
44, 58 and 44 events above 0.5, 0.1 and 0.5 MeV.

A re-evaluation is all or nothing. The lab evaluates the scenario in a separate JavaScript
runtime, runs its `onInit`, replays your accepted `patch` commands on the new config and keeps
the session's event count and seed. It swaps the new hooks in only if all of that succeeds and
the result still fits the initialized kernel. Otherwise it prints
`lab error: re-evaluation refused: …` and the previous hooks, their JavaScript state and the
config stay active. A command file stops with exit code 1 on a refusal; an interactive session
continues. The kernel refuses a re-evaluation that changes geometry, beam, physics, scoring,
output, models or the set of registered hook names. Changing a hook's body or a value only
the hooks read is always accepted. In the example, `beam_energy_mev` is refused and
`edep_threshold_mev` is accepted.

Hook state, such as module variables and `ctx.state`, persists from batch to batch and starts
afresh after each accepted re-evaluation. After every (re)load the lab prints
`Scenario re-evaluated (script generation N, <trigger>).` and one `{"phase":"lab_script",…}`
line with the script generation, why it was made (`trigger`: `start`, `params`, `reload` or
`watch`), the source digests, the overrides and the resolved declarations; `snapshot` repeats it as `lab.script`. Each batch's provenance
and scores record which script generation drove it as
[`lab_script`](output_schema.md#lab-script-identity), and `onInit` is counted once, in the
first batch after each load. Use `run.threads: 1` when hooks accumulate state, as for
`trech run`.

### Restart handshake: kernel-bound edits, `--patches` and per-batch capture

A Geant4 kernel is built once per session, so an edit to geometry, beam, physics, scoring,
output or models can't run on it. The lab tells a client when that happens, so the client can
start a new session that carries the edit:

- After every `patch` command the lab prints
  `{"phase":"lab_patch","changed":true,"patches":2,"restart_required":true}`. `changed` says
  whether the patch changed the config, `patches` counts the patches accepted so far and
  `restart_required` says whether the next batch needs a new kernel. A seed or event-count
  patch gives `false`; a beam patch gives `true`, and a `simulate` on it is refused.
- A re-evaluation (`params`, `reload` or `--watch`) that the kernel cannot take first prints
  `{"phase":"lab_restart_required","trigger":"params","changes":{"beam_energy_mev":3.0}}`, then
  the usual `lab error: re-evaluation refused: …` line.
- `--patches <file>` starts a lab with earlier patches already applied: a JSON array of patch
  objects (or one object), merged in order before the first batch, so the new kernel is built
  from the patched config. The lab prints `Applied N patch(es) from <file>.` and replays them
  over every later re-evaluation, as it does for `patch` commands. The flag is lab only.

The client restarts with the same scenario, the parameter values it last asked for
(`--param`) and every patch so far (`--patches`). Studio's live lab does this for you. The
restart costs a fresh Geant4 initialization; no session yet rebuilds its kernel in place.

`--viz`, `--viz-all` and `--viz-max-trajectories` work in a lab as in `trech run`. Every batch
rewrites `trech_viz_scene.json` and `trech_viz_trajectories.jsonl` for that batch, so a viewer
can redraw after each one. The capture survives re-evaluations, because it is observation
only and the kernel doesn't depend on it.

```sh
echo '[{"beam":{"energyMeV":2.0}}]' > build/dev/patches.json
./build/dev/trech lab examples/lab/live_hook_tuning.js --watch --viz-all \
  --patches build/dev/patches.json --output build/dev/out_live_lab
```

Here the first batch's provenance config and its scene manifest both carry the 2 MeV beam,
not the scenario's 1.25 MeV.

A live lab can run its hooks on V8 too: `trech lab examples/lab/live_hook_tuning.js --watch
--js-engine v8`. Every re-evaluation then uses V8, and each `lab_script` record names the engine
as `js_engine`. This matters when the hooks do real computation per batch, such as a
JavaScript particle model: on V8 a batch finishes sooner, so the lab reaches its target rate
with more events or a finer model. Measure your own hooks with `trech-js-bench` (see the
[V8 guide](v8.md#measure-your-hooks)).

[Lab output and planner fields](output_schema.md#trech-lab-stdout) ·
[Runtime roadmap](../../AGENTS/engine/runtime/ROADMAP.md#priority-queue)
