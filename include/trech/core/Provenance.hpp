#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace trech {

struct ProvenanceRecord {
  std::string phase;
  std::string configJson;
  std::string configHash;
  std::string geant4Version;
  std::string physicsList;
  std::string rngEngine;
  std::vector<std::string> cliArgs;
  std::string macroPath;
  std::string outputDir;
  int nEvents = 0;
  int requestedEvents = 0;
  double timeBudgetSeconds = 0.0;
  double simulationWallSeconds = 0.0;
  std::string stopReason;
  std::uint64_t seed = 0;
  std::string determinismMode = "strict";
  bool predictiveMode = false;
  bool stratifyEnabled = false;
  std::string stratifyModelPath;
  std::string stratifyModelHash;
  bool stratifyModelHashAvailable = false;
  int stratifyTotalCount = 0;
  int stratifyPredictableCount = 0;
  int stratifyExceptionalCount = 0;
  int stratifyLowConfidenceCount = 0;
  int stratifyUnclassifiedCount = 0;
  int stratifySourceThresholdsCount = 0;
  int stratifySourceModelCount = 0;
  int stratifySourceUnknownCount = 0;
  bool hooksEnabled = false;
  // Identity of the deterministic host math (trech_dmath_id()) that hook-layer Math.*, `**`
  // and ctx.rng.normal evaluate with. Written as `hooks_math` only when hooks are enabled, so
  // runs without hooks keep their historical record shape.
  std::string hooksMath;
  // JavaScript engine that ran the hooks ("v8 15.9.128.11"), written as `js_engine` only when it
  // is not QuickJS (the historical engine), so QuickJS records keep their shape.
  std::string jsEngine;
  bool exactScoreReduction = false;
  std::vector<std::string> hooksRegistered;
  int hooksGuardrailMaxStepCallbacks = 0;
  int hooksGuardrailMaxEmitsPerCallback = 0;
  int hooksGuardrailMaxEmitPayloadBytes = 0;
  int hookOnInitCount = 0;
  int hookOnRunStartCount = 0;
  int hookOnEventStartCount = 0;
  int hookOnStepCount = 0;
  int hookOnStepRawCount = 0;
  int hookOnStepDroppedCount = 0;
  int hookOnEventEndCount = 0;
  int hookOnRunEndCount = 0;
  // onTrackStart/onTrackEnd counters, written only when one of them is
  // registered (hookTrackCallbacksActive), so other runs keep their bytes.
  bool hookTrackCallbacksActive = false;
  int hooksGuardrailMaxTrackCallbacks = 0;
  int hookOnTrackStartCount = 0;
  int hookOnTrackStartRawCount = 0;
  int hookOnTrackStartDroppedCount = 0;
  int hookOnTrackEndCount = 0;
  int hookOnTrackEndRawCount = 0;
  int hookOnTrackEndDroppedCount = 0;
  int hookUnknownRegisteredCount = 0;
  int hookPatchCount = 0;
  int hookEmitCount = 0;
  int hookEmitDroppedCount = 0;
  int hookPredictCount = 0;
  int hookOutOfDomainCount = 0;
  // ctx.evolve / ctx.interact steps with a non-finite increment or a NaN result (outside
  // Trech.Methods.Evolve). Serialized only when non-zero, so unaffected runs keep their bytes.
  int hookNonFiniteStepCount = 0;
  std::vector<std::string> modelsLoaded;
  // Snapshot of scenario models and configured separate loaders. Empty when
  // neither is configured; never reconstructed by reopening files.
  std::string modelArtifactsJson;
  // Scenario-backed lab: canonical JSON naming the hook script generation, its source hash
  // and TRECH_VALUE overrides for this batch (`lab_script`). Empty (and absent) otherwise.
  std::string labScriptJson;
  // `trech run` of a JavaScript scenario: the same source identity (entry, sources, data,
  // sources_sha256) as `lab_script`, written as `scenario_sources`, because hook code is not
  // part of config_json. Empty (and absent) for labs, which record `lab_script`, and config runs.
  std::string scenarioSourcesJson;
  // PubChem cache records the script read (`pubchem_inputs`, trech_pubchem_input_snapshot_v1).
  // Empty (and absent) when it read none.
  std::string pubchemInputsJson;
  // Precision profile the scenario resolved for this run ("" when it declares
  // none). `precisionAxisCount` is how many axes it mapped; the axes themselves
  // travel in config_json and in trech_scores.jsonl.
  std::string precisionProfile;
  int precisionAxisCount = 0;
  bool nuclearEnabled = false;
  int nuclearCycleCount = 0;
  int nuclearConsistentCycleCount = 0;
  int systemEventCount = 0;
  double systemEventEdepMeanMeV = 0.0;
  double systemEventEdepVarianceMeV2 = 0.0;
  double systemEventEdepStddevMeV = 0.0;
  // Event-deposit shape (run_end only; see sim/EventMoments.hpp). Written only
  // when systemEventShapeRecorded is true, so run_start keeps its shape.
  bool systemEventShapeRecorded = false;
  double systemEventEdepStderrMeV = 0.0;
  double systemEventEdepMinMeV = 0.0;
  double systemEventEdepMaxMeV = 0.0;
  double systemEventEdepZeroFraction = 0.0;
  bool systemEventEdepShapeDefined = false;
  double systemEventEdepSkewness = 0.0;
  double systemEventEdepExcessKurtosis = 0.0;
  // run_end only: JSON object of the per-event multiplicity, track-length,
  // species and per-volume deposit shape fields, written with the same keys
  // and values as trech_scores.jsonl. Empty keeps the record shape unchanged.
  std::string systemEventShapeJson;
  // Geometry substitutions made by DetectorConstruction. Each entry is
  // {kind, role, volume, requested, resolved, reason}; the block is written
  // only when at least one substitution happened.
  struct GeometryIssue {
    std::string kind;
    std::string role;
    std::string volume;
    std::string requested;
    std::string resolved;
    std::string reason;
    double depthMm = 0.0; // "overlap" issues only
  };
  std::vector<GeometryIssue> geometryIssues;
  // Config keys the parser never read (TrechConfig::unknownKeys); written as
  // `config_unknown_keys` only when non-empty, so other runs keep their bytes.
  std::vector<std::string> configUnknownKeys;
  // onInit override leaves the patcher did not apply; `hook_patch_ignored_paths`
  // is written only when non-empty.
  std::vector<std::string> hookPatchIgnoredPaths;
  // run_end only, when the engine trace is on: canonical JSON of trace::batchSummary() (level,
  // categories, trace file path, batch index, summary hash, totals, verdict), written as `trace`.
  // Empty (and absent) when tracing is off, so untraced records keep their bytes. Never part of
  // config_json or config_hash.
  // Run-end provenance `formal` object (formal::provenanceBlock): written only when the run
  // performed at least one law check, so other runs keep their record shape.
  std::string formalJson;
  std::string traceJson;
  // Post-construction Geant4 overlap check; the `geometry_overlap_check` block
  // is written only when it ran.
  bool geometryOverlapCheckRan = false;
  int geometryOverlapSamplesPerVolume = 0;
  double geometryOverlapToleranceMm = 0.0;
  int geometryOverlapVolumesChecked = 0;
  int geometryOverlapPairsChecked = 0;
  // `geometry.refuseOn` refusal (phase "geometry_refused" only): the kinds the
  // scenario refuses and how many reported issues matched. The
  // `geometry_refusal` block is written only when geometryRefused is true.
  bool geometryRefused = false;
  std::vector<std::string> geometryRefuseOn;
  int geometryRefusedCount = 0;
  // phase "run_failed" only (a `trech run` that stopped before any other provenance record):
  // canonical JSON of the `failure` block (schema trech_run_failure_v1: stage, error, entry
  // script identity). The record is reduced to the facts known at the failure; the seed,
  // determinism and hook fields are written only when the config was parsed
  // (failureConfigParsed), so a script that failed to evaluate claims no seed or mode.
  std::string failureJson;
  // run.precisionTarget (run_start: the target; run_end: also reached/events/achieved): canonical
  // JSON written as `precision_target`, with `requested_events` and (run_end) `stop_reason`.
  // Empty (and absent) for runs without a target, so their records keep their bytes.
  std::string precisionTargetJson;
  bool failureConfigParsed = false;
};

class ProvenanceWriter {
public:
  explicit ProvenanceWriter(const std::string& path);
  void write(const ProvenanceRecord& record) const;

private:
  std::string path_;
};

// Provenance records this process has written (any phase, any writer). `trech run` writes a
// run_failed record only when it stops before writing any other.
std::uint64_t provenanceRecordsWritten();

// Stable algorithm-specific fingerprint for byte identities (not cryptographic).
std::string fnv1a64Hex(const std::string& bytes);
// Lowercase SHA-256 digest of the exact byte sequence (including embedded NULs).
std::string sha256Hex(const std::string& bytes);
std::string hashConfigJson(const std::string& json);
std::string hashFileContents(const std::string& path);

} // namespace trech
