#include "trech/core/Provenance.hpp"

#include <atomic>
#include <fstream>
#include <iomanip>
#include <sstream>

#include <nlohmann/json.hpp>

namespace trech {
namespace {

std::uint64_t fnv1a64(const std::string& input) {
  const std::uint64_t kOffset = 14695981039346656037ull;
  const std::uint64_t kPrime = 1099511628211ull;
  std::uint64_t hash = kOffset;
  for (unsigned char c : input) {
    hash ^= static_cast<std::uint64_t>(c);
    hash *= kPrime;
  }
  return hash;
}

std::atomic<std::uint64_t> recordsWritten{0};

void append(const std::string& path, const nlohmann::json& j) {
  std::ofstream out(path, std::ios::app);
  out << j.dump() << '\n';
  recordsWritten.fetch_add(1, std::memory_order_relaxed);
}

// A run that stopped before Geant4 ran: only what was known at the failure. Never the zero
// counters of a full record, which would read as a run that dispatched nothing.
nlohmann::json failureRecord(const ProvenanceRecord& record) {
  nlohmann::json j;
  j["phase"] = record.phase;
  j["failure"] = nlohmann::json::parse(record.failureJson);
  j["config_json"] = record.configJson;
  j["config_hash"] = record.configHash;
  j["geant4_version"] = record.geant4Version;
  j["cli_args"] = record.cliArgs;
  j["macro_path"] = record.macroPath;
  j["output_dir"] = record.outputDir;
  j["n_events"] = 0;
  if (record.failureConfigParsed) {
    j["requested_events"] = record.requestedEvents;
    j["seed"] = record.seed;
    j["determinism_mode"] = record.determinismMode;
    j["predictive_mode"] = record.predictiveMode;
    j["hooks_registered"] = record.hooksRegistered;
    j["hook_on_init_count"] = record.hookOnInitCount;
    j["models_loaded"] = record.modelsLoaded;
    if (!record.modelArtifactsJson.empty()) {
      j["model_artifacts"] = nlohmann::json::parse(record.modelArtifactsJson);
    }
    if (!record.configUnknownKeys.empty()) {
      j["config_unknown_keys"] = record.configUnknownKeys;
    }
  }
  if (!record.labScriptJson.empty()) {
    j["lab_script"] = nlohmann::json::parse(record.labScriptJson);
  }
  if (!record.scenarioSourcesJson.empty()) {
    j["scenario_sources"] = nlohmann::json::parse(record.scenarioSourcesJson);
  }
  if (!record.pubchemInputsJson.empty()) {
    j["pubchem_inputs"] = nlohmann::json::parse(record.pubchemInputsJson);
  }
  if (!record.traceJson.empty()) {
    j["trace"] = nlohmann::json::parse(record.traceJson);
  }
  return j;
}

} // namespace

std::uint64_t provenanceRecordsWritten() {
  return recordsWritten.load(std::memory_order_relaxed);
}

std::string fnv1a64Hex(const std::string& bytes) {
  const std::uint64_t hash = fnv1a64(bytes);
  std::ostringstream out;
  out << std::hex << std::setw(16) << std::setfill('0') << hash;
  return out.str();
}

std::string hashConfigJson(const std::string& json) {
  // TODO: replace with SHA-256 once the provenance format is finalized.
  return fnv1a64Hex(json);
}

std::string hashFileContents(const std::string& path) {
  if (path.empty()) {
    return {};
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return {};
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
  return hashConfigJson(bytes);
}

ProvenanceWriter::ProvenanceWriter(const std::string& path) : path_(path) {}

void ProvenanceWriter::write(const ProvenanceRecord& record) const {
  if (record.phase == "run_failed") {
    append(path_, failureRecord(record));
    return;
  }
  nlohmann::json j;
  j["phase"] = record.phase;
  j["config_json"] = record.configJson;
  j["config_hash"] = record.configHash;
  j["geant4_version"] = record.geant4Version;
  j["physics_list"] = record.physicsList;
  j["rng_engine"] = record.rngEngine;
  j["cli_args"] = record.cliArgs;
  j["macro_path"] = record.macroPath;
  j["output_dir"] = record.outputDir;
  j["n_events"] = record.nEvents;
  if (record.timeBudgetSeconds > 0.0) {
    j["requested_events"] = record.requestedEvents;
    j["time_budget_seconds"] = record.timeBudgetSeconds;
    if (record.phase == "run_end") {
      j["simulation_wall_seconds"] = record.simulationWallSeconds;
      j["stop_reason"] = record.stopReason;
    }
  }
  if (!record.precisionTargetJson.empty()) {
    j["requested_events"] = record.requestedEvents;
    j["precision_target"] = nlohmann::json::parse(record.precisionTargetJson);
    if (record.phase == "run_end") j["stop_reason"] = record.stopReason;
  }
  j["seed"] = record.seed;
  j["determinism_mode"] = record.determinismMode;
  j["predictive_mode"] = record.predictiveMode;
  if (!record.precisionProfile.empty()) {
    // Conditionally written, like the config block: a scenario that declares no
    // profile keeps its historical provenance record shape.
    j["precision_profile"] = record.precisionProfile;
    j["precision_axis_count"] = record.precisionAxisCount;
  }
  j["stratify_enabled"] = record.stratifyEnabled;
  j["stratify_model_path"] = record.stratifyModelPath;
  j["stratify_model_hash"] = record.stratifyModelHash;
  j["stratify_model_hash_available"] = record.stratifyModelHashAvailable;
  j["stratify_total_count"] = record.stratifyTotalCount;
  j["stratify_predictable_count"] = record.stratifyPredictableCount;
  j["stratify_exceptional_count"] = record.stratifyExceptionalCount;
  j["stratify_low_confidence_count"] = record.stratifyLowConfidenceCount;
  j["stratify_unclassified_count"] = record.stratifyUnclassifiedCount;
  j["stratify_source_thresholds_count"] = record.stratifySourceThresholdsCount;
  j["stratify_source_model_count"] = record.stratifySourceModelCount;
  j["stratify_source_unknown_count"] = record.stratifySourceUnknownCount;
  j["hooks_enabled"] = record.hooksEnabled;
  if (record.hooksEnabled && !record.hooksMath.empty()) {
    j["hooks_math"] = record.hooksMath;
  }
  if (record.hooksEnabled && !record.jsEngine.empty()) {
    j["js_engine"] = record.jsEngine;
  }
  if (record.exactScoreReduction) {
    j["score_reduction"] = "exact_binary64_sum_v1";
  }
  j["hooks_registered"] = record.hooksRegistered;
  j["hooks_guardrail_max_step_callbacks"] = record.hooksGuardrailMaxStepCallbacks;
  j["hooks_guardrail_max_emits_per_callback"] = record.hooksGuardrailMaxEmitsPerCallback;
  j["hooks_guardrail_max_emit_payload_bytes"] = record.hooksGuardrailMaxEmitPayloadBytes;
  j["hook_on_init_count"] = record.hookOnInitCount;
  j["hook_on_run_start_count"] = record.hookOnRunStartCount;
  j["hook_on_event_start_count"] = record.hookOnEventStartCount;
  j["hook_on_step_count"] = record.hookOnStepCount;
  j["hook_on_step_raw_count"] = record.hookOnStepRawCount;
  j["hook_on_step_dropped_count"] = record.hookOnStepDroppedCount;
  j["hook_on_event_end_count"] = record.hookOnEventEndCount;
  j["hook_on_run_end_count"] = record.hookOnRunEndCount;
  if (record.hookTrackCallbacksActive) {
    j["hooks_guardrail_max_track_callbacks"] = record.hooksGuardrailMaxTrackCallbacks;
    j["hook_on_track_start_count"] = record.hookOnTrackStartCount;
    j["hook_on_track_start_raw_count"] = record.hookOnTrackStartRawCount;
    j["hook_on_track_start_dropped_count"] = record.hookOnTrackStartDroppedCount;
    j["hook_on_track_end_count"] = record.hookOnTrackEndCount;
    j["hook_on_track_end_raw_count"] = record.hookOnTrackEndRawCount;
    j["hook_on_track_end_dropped_count"] = record.hookOnTrackEndDroppedCount;
  }
  j["hook_unknown_registered_count"] = record.hookUnknownRegisteredCount;
  j["hook_patch_count"] = record.hookPatchCount;
  j["hook_emit_count"] = record.hookEmitCount;
  j["hook_emit_dropped_count"] = record.hookEmitDroppedCount;
  j["hook_predict_count"] = record.hookPredictCount;
  j["hook_predict_out_of_domain_count"] = record.hookOutOfDomainCount;
  if (record.hookNonFiniteStepCount > 0) j["hook_non_finite_step_count"] = record.hookNonFiniteStepCount;
  j["models_loaded"] = record.modelsLoaded;
  if (!record.modelArtifactsJson.empty()) {
    j["model_artifacts"] = nlohmann::json::parse(record.modelArtifactsJson);
  }
  if (!record.labScriptJson.empty()) {
    j["lab_script"] = nlohmann::json::parse(record.labScriptJson);
  }
  if (!record.scenarioSourcesJson.empty()) {
    j["scenario_sources"] = nlohmann::json::parse(record.scenarioSourcesJson);
  }
  if (!record.pubchemInputsJson.empty()) {
    j["pubchem_inputs"] = nlohmann::json::parse(record.pubchemInputsJson);
  }
  j["nuclear_enabled"] = record.nuclearEnabled;
  j["nuclear_cycle_count"] = record.nuclearCycleCount;
  j["nuclear_consistent_cycle_count"] = record.nuclearConsistentCycleCount;
  j["system_event_count"] = record.systemEventCount;
  j["system_event_edep_mean_mev"] = record.systemEventEdepMeanMeV;
  j["system_event_edep_variance_mev2"] = record.systemEventEdepVarianceMeV2;
  j["system_event_edep_stddev_mev"] = record.systemEventEdepStddevMeV;
  if (record.systemEventShapeRecorded) {
    j["system_event_edep_stderr_mev"] = record.systemEventEdepStderrMeV;
    j["system_event_edep_min_mev"] = record.systemEventEdepMinMeV;
    j["system_event_edep_max_mev"] = record.systemEventEdepMaxMeV;
    j["system_event_edep_zero_fraction"] = record.systemEventEdepZeroFraction;
    j["system_event_edep_shape_defined"] = record.systemEventEdepShapeDefined;
    if (record.systemEventEdepShapeDefined) {
      j["system_event_edep_skewness"] = record.systemEventEdepSkewness;
      j["system_event_edep_excess_kurtosis"] = record.systemEventEdepExcessKurtosis;
    } else {
      j["system_event_edep_skewness"] = nullptr;
      j["system_event_edep_excess_kurtosis"] = nullptr;
    }
  }
  if (!record.systemEventShapeJson.empty()) {
    const auto shape = nlohmann::json::parse(record.systemEventShapeJson, nullptr, false);
    if (shape.is_object()) {
      for (const auto& item : shape.items()) {
        j[item.key()] = item.value();
      }
    }
  }
  if (!record.geometryIssues.empty()) {
    nlohmann::json issues = nlohmann::json::array();
    int materialFallbacks = 0;
    int parentFallbacks = 0;
    int skipped = 0;
    int overlaps = 0;
    for (const auto& issue : record.geometryIssues) {
      nlohmann::json entry = {{"kind", issue.kind},
                              {"role", issue.role},
                              {"volume", issue.volume},
                              {"requested", issue.requested},
                              {"resolved", issue.resolved},
                              {"reason", issue.reason}};
      if (issue.kind == "overlap") {
        entry["depth_mm"] = issue.depthMm;
      }
      issues.push_back(entry);
      materialFallbacks += issue.kind == "material_fallback" ? 1 : 0;
      parentFallbacks += issue.kind == "parent_fallback" ? 1 : 0;
      skipped += issue.kind == "volume_skipped" ? 1 : 0;
      overlaps += issue.kind == "overlap" ? 1 : 0;
    }
    j["geometry_resolution"] = {{"schema", "trech_geometry_resolution_v1"},
                                {"material_fallback_count", materialFallbacks},
                                {"parent_fallback_count", parentFallbacks},
                                {"volume_skipped_count", skipped},
                                {"overlap_count", overlaps},
                                {"issues", issues}};
  }
  if (record.geometryOverlapCheckRan) {
    int overlaps = 0;
    for (const auto& issue : record.geometryIssues) {
      overlaps += issue.kind == "overlap" ? 1 : 0;
    }
    j["geometry_overlap_check"] = {{"schema", "trech_geometry_overlap_check_v1"},
                                   {"method", "geant4_solid_surface_sampling"},
                                   {"samples_per_volume", record.geometryOverlapSamplesPerVolume},
                                   {"tolerance_mm", record.geometryOverlapToleranceMm},
                                   {"volumes_checked", record.geometryOverlapVolumesChecked},
                                   {"pairs_checked", record.geometryOverlapPairsChecked},
                                   {"overlap_count", overlaps},
                                   {"clean", overlaps == 0}};
  }

  if (!record.configUnknownKeys.empty()) {
    j["config_unknown_keys"] = record.configUnknownKeys;
  }
  if (!record.hookPatchIgnoredPaths.empty()) {
    j["hook_patch_ignored_paths"] = record.hookPatchIgnoredPaths;
  }
  if (!record.formalJson.empty()) {
    j["formal"] = nlohmann::json::parse(record.formalJson);
  }
  if (!record.traceJson.empty()) {
    j["trace"] = nlohmann::json::parse(record.traceJson);
  }

  if (record.geometryRefused) {
    j["geometry_refusal"] = {{"schema", "trech_geometry_refusal_v1"},
                             {"refuse_on", record.geometryRefuseOn},
                             {"refused_count", record.geometryRefusedCount}};
  }

  append(path_, j);
}

} // namespace trech
