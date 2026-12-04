// Typed inputs for CLI, libraries and Studio. Factories resolve at the physics declaration.
TRECH_PARAMETERS({
"physics_source": function() { return Object.assign({}, {
  label: "Osmotic physics source", group: "Inference",
  description: "operator = learned ctx.evolve particle motion + ctx.react channel passage (normal path); " +
               "reference = retired JS Langevin/passage law for audit only. The membrane response is " +
               "the authored law on both.",
  choices: ["reference", "operator"], default: "operator"
}, {type: "choice"}); },
"harvest_membrane_teacher": function() { return Object.assign({}, {
  label: "Harvest membrane teacher", group: "Inference",
  description: "Record sampled membrane-node inputs and updates from the authored law for training.",
  default: false
}, {type: "boolean"}); }
});
globalThis.TRECH_UI_DESCRIPTOR = undefined;
