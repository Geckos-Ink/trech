// Typed inputs for CLI, libraries and Studio. Factories resolve at the physics declaration.
TRECH_PARAMETERS({
"physics_source": function() { return Object.assign({}, {
  label: "Osmotic physics source", group: "Inference",
  description: "operator = learned ctx.evolve particle motion + ctx.react channel passage (normal path); " +
               "reference = retired JS Langevin/passage law for audit only. The membrane is the authored " +
               "law on both unless membrane_source=operator.",
  choices: ["reference", "operator"], default: "operator"
}, {type: "choice"}); },
"harvest_membrane_teacher": function() { return Object.assign({}, {
  label: "Harvest membrane teacher", group: "Inference",
  description: "Record sampled membrane-node inputs and updates from the authored law for training.",
  default: false
}, {type: "boolean"}); },
"membrane_source": function() { return Object.assign({}, {
  label: "Membrane response source", group: "Inference",
  description: "reference = the authored pressure/area/bending law (normal path until the operator is " +
               "promoted); operator = the learned per-vertex ctx.evolve membrane candidate. Only read with " +
               "physics_source=operator: the reference path is strict and always runs the authored law.",
  choices: ["reference", "operator"], default: "reference"
}, {type: "choice"}); },
"shadow_membrane_teacher": function() { return Object.assign({}, {
  label: "Shadow membrane teacher", group: "Inference",
  description: "Validation: advance a second membrane by the retired law under the same measured pressures " +
               "and report how far the operator's membrane departs from it (membrane_source=operator only).",
  default: false
}, {type: "boolean"}); },
"membrane_pressure_mobility": function() { return Object.assign({}, {
  label: "Membrane pressure mobility", group: "Membrane",
  description: "Radial drag of the membrane per unit pressure difference across it.",
  default: 1000.0, min: 500.0, max: 1600.0
}, {type: "number"}); },
"membrane_mobility": function() { return Object.assign({}, {
  label: "Membrane mobility", group: "Membrane",
  description: "Overdamped radial mobility of the membrane vertices.",
  default: 6.0, min: 3.0, max: 9.0
}, {type: "number"}); },
"membrane_area_stiffness": function() { return Object.assign({}, {
  label: "Lipid area stiffness", group: "Membrane",
  description: "Energy weight of the relative lipid-area change (A/A0 - 1)^2.",
  default: 3.0, min: 1.5, max: 5.0
}, {type: "number"}); },
"membrane_bend_stiffness": function() { return Object.assign({}, {
  label: "Membrane bending stiffness", group: "Membrane",
  description: "Energy weight of the umbrella-Laplacian bending term.",
  default: 0.004, min: 0.002, max: 0.007
}, {type: "number"}); }
});
globalThis.TRECH_UI_DESCRIPTOR = undefined;
