// The demo's Geant4 runs as harvests (see ml/README.md): one harvest per data split, with
// disjoint seeds, so training, selection, test and calibration runs never share a seed.
// `trech-ml harvest ml/harvests/event_step_count.harvest.js` runs them all and resumes;
// `--harvest event_step_count_test` runs one split. A definition can train on a split's
// `dirs` when it includes this file.
const scenario = "examples/scenarios/config_stratify/config_stratify.js";
globalThis.ML_DEMO_HARVESTS = {
  train: TRECH_ML.defineHarvest({ name: "event_step_count_train", scenario, output: "build/ml_demo/harvest/train",
                                  seeds: [1001, 1002, 1003, 1004] }),
  valid: TRECH_ML.defineHarvest({ name: "event_step_count_valid", scenario, output: "build/ml_demo/harvest/valid",
                                  seeds: [1005, 1006] }),
  test: TRECH_ML.defineHarvest({ name: "event_step_count_test", scenario, output: "build/ml_demo/harvest/test",
                                 seeds: [1007, 1008] }),
  cal: TRECH_ML.defineHarvest({ name: "event_step_count_cal", scenario, output: "build/ml_demo/harvest/cal",
                                seeds: [1009, 1010] })
};
