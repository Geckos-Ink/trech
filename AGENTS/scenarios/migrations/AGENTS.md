# Scenario law migration ledger — context and contracts

[Root principles](../../../AGENTS.md) · [Root roadmap](../../../ROADMAP.md) · [Parent](../AGENTS.md) · [Roadmap](ROADMAP.md)

Related owners: [Operator migration contract](../../engine/operators/migration/AGENTS.md) · [Operator migration prerequisites](../../engine/operators/prerequisites/AGENTS.md).

Read the root principles and the parent handbook first; then open only the subcategory relevant to the task. Source paths and shell commands in code spans/blocks are repository-relative unless stated otherwise; Markdown links resolve from this file.

This branch covers scenario law migration ledger. The generated
[scenario purity report](../../../docs/validation/TRECH_current_scenarios_purity.md) shows the ledger per bundle,
next to static normal-path evidence, model provenance and recorded validation. Its review flags
point at hand-authored normal-path models and at ledger/companion disagreements. Use the linked parent and related owners for implementation contracts and source maps; the paired roadmap records its delivery and validation requirements.

The osmotic cell's membrane has an operator candidate (2026-12-05, not promoted):
`osmotic_membrane_operator` (micro `ctx.evolve`, role `osmotic_membrane_response`, no element
kind) is called once per substep over the 642 vertices when `membrane_source=operator`. JS supplies only geometry (`TRECH_MESH_GEOMETRY` derivatives,
`TRECH_MESH_UMBRELLA` bending), the measured pressures and the four declared membrane constants
(typed parameters `membrane_pressure_mobility`, `membrane_mobility`, `membrane_area_stiffness`,
`membrane_bend_stiffness`); the engine integrates and bounds `rho`. `membrane_source` (default
`reference`) is read only when `physics_source=operator`; the strict reference path always runs the
authored `referenceIntegrateMembrane`, whose per-substep steps come from `referenceMembraneSteps`
so the authored output stays byte-identical. Never route the operator path back through that
function except as a labelled teacher (`TRECH_TRACE.role("teacher", …)`). Promotion means flipping
`membrane_source` to `operator`, `OsmoticMembraneOperatorTracksTeacher.PROMOTED` to True and the
ledger entry to `operator_backed` together.

The osmosis validation companion owns the optional `osmotic_membrane_teacher` emit (schema v2:
`membrane_area`, `membrane_area0`, `membrane_mobility`, plus `membrane_source`) and the
validation-only shadow membrane (`shadow_membrane_teacher`): a second membrane the retired law
advances under the same measured pressures, summarised as `final_summary.membrane_shadow` and
graded by `osmotic_membrane_operator_tracks_teacher` on the suite's
`out_osmotic_membrane_operator` run. With the operator membrane the harvest
labels the operator's visited states with the retired law (never applied); that is how the
operator's round-1 training covers its own rollouts. The companion samples rotating vertices
without advancing the RNG. Both typed flags are off by default and appear in `hooks.inputs` when
enabled. `trech_osmotic_membrane_teacher` checks the labels on all three membrane/particle
combinations, byte-identical normal output with the harvest, and that the shadow changes only the
summary block. [Harvest guide](../../../docs/scenarios/testscenario_osmotic-todo.md#harvesting-membrane-node-training-rows) ·
[Membrane operator candidate](../../../docs/scenarios/testscenario_osmotic-todo.md#the-membrane-operator-candidate-2026-12-05)

The hook inventory includes `particle_observer_cascade` as `no_active_material_law`: it predicts
properties through learned inference without an authored material-state evolution law. Its bounded
observer validation is a separate capability and does not close any remaining dynamics migration.
