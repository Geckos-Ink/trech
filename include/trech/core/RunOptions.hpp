#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace trech {

struct TrechConfig;
class JsRuntime;
class SimulationBudget;
class PrecisionTarget;

namespace ml {
struct StratifierModelSnapshot;
}

namespace sim {
struct DerivedOpticsResult;
struct AnalyticCheckResult;
struct MaterialProbeResult;
struct GeometryResolutionReport;
}

enum class CliCommand {
  Run,
  Inspect,
  Lab,
  Arch,
  Budget,
  Engines,
};

// onInit tallies one batch reports (patch/emit/predict counts and unapplied override paths).
struct HookInitTallies {
  bool dispatched = false;
  int patchCount = 0;
  std::vector<std::string> ignoredPatchPaths;
  int emitCount = 0;
  int emitDroppedCount = 0;
  int predictCount = 0;
  int outOfDomainCount = 0;
  int nonFiniteStepCount = 0;  // ctx.evolve / ctx.interact steps outside the bounded-step theorems
};

// Mutable only between BeamOn calls. A real-time lab keeps one initialized
// Geant4 kernel alive, while each compatible batch still needs truthful
// per-batch event counts and canonical configuration provenance.
struct RuntimeRunMetadata {
  int nEvents = 0;
  std::uint64_t seed = 0;
  std::string configJson;
  // Scenario-backed lab only (`trech lab <experiment.js>`). When set, this batch reports
  // `hookInit` instead of the RunOptions tallies copied when the kernel was built: onInit
  // runs once per script (re)load, so only the first batch after a load counts it.
  bool hasHookInit = false;
  HookInitTallies hookInit;
  // Canonical JSON identity of the hook script generation that drives this batch (provenance
  // `lab_script`); empty outside a scenario-backed lab.
  std::string labScriptJson;
};

struct RunOptions {
  CliCommand command = CliCommand::Run;
  std::string experimentPath;
  std::string configPath;
  std::string commandsPath;
  std::string macroPath;
  std::string outputDir = ".";
  bool enableUi = false;
  // --strict-config: refuse a config with keys the engine never reads.
  bool strictConfig = false;
  bool hasSeedOverride = false;
  std::uint64_t seedOverride = 0;
  bool hasEventOverride = false;
  int eventOverride = 0;
  // Zero leaves scenario defaults untouched. Refinement is resolved in JS;
  // wall time is an explicit predictive-only, event-boundary budget.
  double refinement = 0.0;
  double timeBudgetSeconds = 0.0;
  // --precision-target: overrides run.precisionTarget.relativeStderr (0 = keep the config's).
  double precisionRelativeStderr = 0.0;
  // --precision-volume: overrides run.precisionTarget.volume (empty = keep the config's).
  std::string precisionVolume;
  // --precision-tally: overrides run.precisionTarget.tally (empty = keep the config's).
  std::string precisionTally;
  // Observation-only 3D capture (`--viz`/`--viz-all`/`--viz-max-trajectories`):
  // turns on the Geant4 trajectory recorder + scene manifest for this run
  // without editing the scenario, so any experiment can be replayed in the
  // classic 3D viewer. Recording never alters transport, but the captured
  // run's serialized config (and hash) honestly records viz as enabled.
  bool captureViz = false;
  bool captureVizNonOptical = false;
  int captureVizMaxTrajectories = 0;
  // Repeatable `name=<json>` overrides consumed by TRECH_VALUE calls while
  // evaluating a JavaScript scenario. Ordinary runs leave this empty, so each
  // declaration returns its authored default.
  std::vector<std::string> scriptParameterOverrides;
  // `trech lab <experiment.js> --watch`: before each batch, re-evaluate the scenario when a
  // file it read changed on disk (same transactional rules as the `reload` command).
  bool labWatch = false;
  // `trech lab --patches <file.json>`: config merge patches (a JSON array of objects, or one
  // object) applied in order before the first batch, as if sent as `patch` commands. Studio
  // restarts a lab with every patch it sent so far when one needs a fresh Geant4 kernel.
  std::string labPatchesPath;
  // `--js-engine quickjs|v8`: the JavaScript engine for every runtime this command creates
  // (empty keeps TRECH_JS_ENGINE or the build default). Validated here, applied by the CLI.
  std::string jsEngine;
  // `--trace <level>[:<cats>]`, `--trace-file <path>`, `--trace-stderr`: the observation-only
  // engine trace (trech/core/Trace.hpp). Empty spec keeps $TRECH_TRACE (off when unset). Never
  // part of the config or its hash.
  std::string traceSpec;
  std::string traceFile;
  bool traceStderr = false;
  // `--formal-audit <path>`: a scripts/check_lean_laws.py --report file whose Lean identity a run
  // that performs law checks copies into its provenance `formal` object (falls back to
  // $TRECH_FORMAL_AUDIT). Never part of the config or its hash; the run never invokes Lean.
  std::string formalAuditPath;
  // `trech arch <job.json>`: generator override (evolvo|classic) and
  // Python interpreter for the Evolvo worker; empty keeps the job's values.
  std::string archGenerator;
  std::string archPython;
  // `trech budget`: the learner shape the capacity is computed for.
  int budgetFeatures = 4;
  int budgetTargets = 2;
  std::string physicsList;
  std::string rngEngine;
  std::vector<std::string> cliArgs;
  bool dnaPhysicsEnabled = false;
  int dnaPhysicsOption = 0;
  bool dnaChemistryEnabled = false;
  int dnaChemistryOption = 0;
  JsRuntime* hookRuntime = nullptr;
  // True once the CLI dispatched onInit through a JS runtime. A config-only lab
  // runs no JavaScript, so a registered onInit is not counted there; a scenario-backed
  // lab reports each load's onInit through RuntimeRunMetadata instead.
  bool hookInitDispatched = false;
  int hookInitPatchCount = 0;
  // Leaf paths of the onInit override that were not applied (HookDispatchReport).
  std::vector<std::string> hookInitIgnoredPatchPaths;
  int hookInitEmitCount = 0;
  int hookInitEmitDroppedCount = 0;
  int hookInitPredictCount = 0;
  int hookInitOutOfDomainCount = 0;
  int hookInitNonFiniteStepCount = 0;
  // Names of scenario-declared learned-inference models that actually loaded
  // (for provenance); sorted deterministically by JsRuntime.
  std::vector<std::string> modelsLoaded;
  std::string modelArtifactsJson;
  std::shared_ptr<const ml::StratifierModelSnapshot> stratifierModelSnapshot;
  std::shared_ptr<std::vector<sim::DerivedOpticsResult>> derivedOptics;
  // Classical-formula predictions computed after Geant4 initialization (see
  // sim::computeAnalyticChecks). RunAction pairs each with the run's measured
  // tally at run end and emits the comparison.
  std::shared_ptr<std::vector<sim::AnalyticCheckResult>> analyticChecks;
  // Geant4 material-composition probes (opt-in via cfg.materialProbe). Filled
  // after Geant4 initialization in GeantRunner (the material table must exist),
  // then RunAction emits them to scores and exposes them to hooks as
  // ctx.materials. Same shared-carrier pattern as analyticChecks above.
  std::shared_ptr<std::vector<sim::MaterialProbeResult>> materialProbes;
  // Filled by DetectorConstruction::Construct() during Initialize: material and
  // parent substitutions plus volumes that were not built. RunAction copies a
  // non-empty report into provenance.
  std::shared_ptr<sim::GeometryResolutionReport> geometryResolution;
  std::shared_ptr<RuntimeRunMetadata> runtimeMetadata;
  std::shared_ptr<SimulationBudget> simulationBudget;
  // run.precisionTarget: the serial run stops once its event-deposit mean is precise enough.
  std::shared_ptr<PrecisionTarget> precisionTarget;
  bool showHelp = false;
  bool valid = true;
  std::string error;
};

std::string runUsage();

// Where a run reads a separately loaded model artifact (`optics.derive.surrogateModelPath`,
// `stratify.modelPath`). A relative path is read as given, from the working directory; when
// no regular file exists there, it is read from the experiment's directory instead, the rule
// the JS host already applies to `models[].path`. Absolute paths, an empty experiment path and
// paths found nowhere are returned unchanged. Provenance keeps the declared path, so config
// hashes do not depend on where a run was started.
std::string resolveArtifactPath(const std::string& declared, const std::string& experimentPath);
RunOptions parseRunOptions(int argc, char** argv);
void applyRunOverrides(TrechConfig& cfg, const RunOptions& options);
// The observation-only capture overrides (`--viz`, `--viz-all`, `--viz-max-trajectories`) alone:
// part of applyRunOverrides, and re-applied by the lab to each re-evaluated scenario config so a
// captured session keeps capturing (the capture is part of the kernel signature).
void applyCaptureOverrides(TrechConfig& cfg, const RunOptions& options);
// Resolves the trace options (CLI over $TRECH_TRACE*; default file <output>/trech_trace.jsonl)
// and installs them. Returns true when tracing is active.
bool configureTraceFromOptions(const RunOptions& options);

} // namespace trech
