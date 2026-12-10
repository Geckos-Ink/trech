// Typed inputs for CLI, libraries and Studio. Factories resolve at the physics declaration.
TRECH_PARAMETERS({
"gas": function() { return Object.assign({}, {
  label: "Gas", group: "System",
  description: "The declared molecule filling the cylinder: argon (no internal levels), nitrogen " +
               "(free rotation, frozen vibration), carbon dioxide (partly excited bend) or normal " +
               "hydrogen (ortho/para spin isomers; use a 77 K start to see its rotation freeze out).",
  choices: ["carbon_dioxide", "nitrogen", "argon", "hydrogen"], default: "carbon_dioxide"
}, {type: "choice"}); },
"initial_temperature_k": function() { return Object.assign({}, {
  label: "Initial temperature (K)", group: "System",
  description: "Temperature of the fill and of the cylinder walls before the stroke.",
  default: 300.0, min: 40.0, max: 1000.0
}, {type: "number"}); },
"fill_amount_mol": function() { return Object.assign({}, {
  label: "Fill amount (mol)", group: "System",
  description: "Amount of gas loaded into the 50 mm x 200 mm cylinder (0.016 mol is about 1 atm at " +
               "300 K; 0.0622 mol about 1 atm at 77 K). The temperature change does not depend on it; " +
               "the heat flow to the walls does.",
  default: 0.016, min: 0.0005, max: 0.5
}, {type: "number"}); },
"compression_ratio": function() { return Object.assign({}, {
  label: "Compression ratio V0/V1", group: "Piston",
  description: "How far the piston compresses the gas (constant-speed stroke).",
  default: 5.0, min: 1.5, max: 10.0
}, {type: "number"}); },
"compression_time_s": function() { return Object.assign({}, {
  label: "Stroke time (s)", group: "Piston",
  description: "Duration of the stroke. Short against the heat-loss time, so the stroke is nearly " +
               "adiabatic; long against every internal relaxation time except the frozen vibrations.",
  default: 0.5, min: 0.01, max: 20.0
}, {type: "number"}); },
"hold_time_s": function() { return Object.assign({}, {
  label: "Hold time (s)", group: "Piston",
  description: "How long the piston then holds while the heat disperses into the steel head and piston.",
  default: 120.0, min: 1.0, max: 1200.0
}, {type: "number"}); },
"molecules_per_slab": function() { return Object.assign({}, {
  label: "Molecules per slab", group: "Precision",
  description: "Representative molecules carrying quantum numbers in each of the 16 slabs. The " +
               "temperature's sampling noise falls as one over the square root of the total.",
  default: 600, min: 50, max: 4000
}, {type: "number"}); }
});
globalThis.TRECH_UI_DESCRIPTOR = undefined;
