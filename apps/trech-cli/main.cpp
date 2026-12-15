#include "trech/core/Config.hpp"
#include "trech/core/LabSession.hpp"
#include "trech/core/Provenance.hpp"
#include "trech/core/RunOptions.hpp"
#include "trech/core/Trace.hpp"
#include "trech/js/JsRuntime.hpp"
#include "trech/js/LabScriptHost.hpp"
#include "trech/ml/ArchitectureGenerator.hpp"
#include "trech/ml/ComputeBudget.hpp"

#ifdef TRECH_HAS_GEANT4
#include "trech/sim/GeantRunner.hpp"
#endif

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

std::string readFileContents(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    throw std::runtime_error("Cannot open config file: " + path);
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

// One stderr line per config key the engine never reads (a misspelling or a
// field another tool consumes); the run proceeds, and provenance records them.
void warnIgnoredConfigKeys(const std::vector<std::string>& keys) {
  for (const auto& key : keys) {
    std::cerr << "TRECH config: ignoring unknown key '" << key << "' (the engine does not read it)\n";
  }
}

void warnUnknownConfigKeys(const trech::TrechConfig& cfg, const trech::RunOptions& options) {
  if (options.strictConfig) {
    trech::requireNoUnknownConfigKeys(cfg);  // refuse before any run or lab session starts
  }
  warnIgnoredConfigKeys(cfg.unknownKeys);
}

void warnIgnoredInitPaths(const trech::HookInitTallies& init) {
  for (const auto& path : init.ignoredPatchPaths) {
    std::cerr << "TRECH hooks: onInit override '" << path
              << "' was not applied (not a patchable field, or wrong type)\n";
  }
}

// Where a `trech run` stopped. A run that stops before Geant4 writes any provenance record
// writes one `run_failed` record instead, so its output directory says which script failed, at
// which stage and why, and a traced run's reference points at the batch summary it closed.
struct RunFailureContext {
  std::string stage = "evaluate";
  std::string configJson;                  // the evaluated config, once evaluation returned
  std::optional<trech::TrechConfig> config;  // once it parsed (onInit patches included)
};

nlohmann::json scriptIdentity(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (!in && !in.eof()) return {{"path", path}, {"readable", false}};
  if (!std::filesystem::is_regular_file(path)) return {{"path", path}, {"readable", false}};
  return {{"path", path},
          {"readable", true},
          {"fnv1a64", trech::fnv1a64Hex(bytes)},
          {"sha256", trech::sha256Hex(bytes)},
          {"size_bytes", bytes.size()}};
}

// `js` is the runtime whose models loaded (null when none survived, as in a lab whose
// evaluation failed). `labScript` is the failed lab generation's identity; a lab record also
// names its command, and a lab started from `--config` identifies that file, not a script.
void writeRunFailure(const RunFailureContext& context, const trech::RunOptions& options,
                     const trech::JsRuntime* js, const std::string& error,
                     const nlohmann::json* labScript = nullptr) {
  if (trech::provenanceRecordsWritten() > 0) return;  // run_start/run_end/refusal already speak
  trech::ProvenanceRecord record;
  record.phase = "run_failed";
  if (context.config) {
    record.configJson = trech::configToJsonString(*context.config);
  } else {
    record.configJson = context.configJson;
  }
  record.configHash = record.configJson.empty() ? "" : trech::hashConfigJson(record.configJson);
#ifdef TRECH_HAS_GEANT4
  record.geant4Version = trech::geant4LibraryVersion();
#endif
  record.cliArgs = options.cliArgs;
  record.macroPath = options.macroPath;
  record.outputDir = options.outputDir;
  if (context.config) {
    const auto& cfg = *context.config;
    record.failureConfigParsed = true;
    record.requestedEvents = cfg.run.nEvents;
    record.seed = cfg.run.seed;
    record.determinismMode = cfg.determinism.mode == "predictive" ? "predictive" : "strict";
    record.predictiveMode = record.determinismMode == "predictive";
    record.hooksRegistered = cfg.hooks.registered;
    record.hookOnInitCount = options.hookInitDispatched ? 1 : 0;
    if (js) {
      record.modelsLoaded = js->loadedModelNames();
      record.modelArtifactsJson = js->modelArtifactsJson();
    }
    record.configUnknownKeys = cfg.unknownKeys;
  }
  nlohmann::json failure = {{"schema", "trech_run_failure_v1"},
                            {"stage", context.stage},
                            {"error", error},
                            {"config_evaluated", !context.configJson.empty()},
                            {"config_parsed", context.config.has_value()}};
  if (options.command == trech::CliCommand::Lab) {
    failure["command"] = "lab";
    if (labScript && !labScript->empty()) record.labScriptJson = labScript->dump();
  }
  if (js) record.pubchemInputsJson = js->pubchemInputsJson();  // the reads before the failure
  if (js && options.command == trech::CliCommand::Run && !options.experimentPath.empty()) {
    // The sources the evaluation read before it stopped, as on run_start/run_end.
    record.scenarioSourcesJson = trech::scenarioSourceIdentity(options.experimentPath, js->sourceDigests()).dump();
  }
  if (options.command == trech::CliCommand::Lab && options.experimentPath.empty()) {
    failure["config_file"] = scriptIdentity(options.configPath);
  } else {
    failure["script"] = scriptIdentity(options.experimentPath);
  }
  record.failureJson = failure.dump();
  trech::trace::record(trech::trace::Level::Info, "run", "error",
                       {{"what", error}, {"stage", context.stage}});
  const auto reference = trech::trace::batchSummary(-1);
  if (!reference.is_null()) record.traceJson = reference.dump();
  try {
    std::filesystem::path path(options.outputDir.empty() ? "." : options.outputDir);
    std::filesystem::create_directories(path);
    trech::ProvenanceWriter((path / "trech_provenance.jsonl").string()).write(record);
  } catch (const std::exception& writeError) {
    std::cerr << "TRECH error: could not write run_failed provenance: " << writeError.what() << "\n";
  }
}

// Info-level record of what the engine was handed: the attribution baseline for the trace.
void traceRunStart(const char* command, const trech::TrechConfig& cfg,
                   const trech::RunOptions& options) {
  if (!trech::trace::enabled(trech::trace::Level::Info, "run")) return;
  nlohmann::json models = nlohmann::json::array();
  for (const auto& model : cfg.models) {
    models.push_back({{"name", model.name}, {"path", model.path}, {"scale", model.scale}});
  }
  trech::trace::record(
      trech::trace::Level::Info, "run", std::string(command) + " start",
      {{"experiment", options.experimentPath},
       {"determinism", cfg.determinism.mode},
       {"inference_enabled", cfg.determinism.mode == "predictive"},
       {"events", cfg.run.nEvents},
       {"seed", cfg.run.seed},
       {"hooks_registered", cfg.hooks.registered},
       {"models_declared", models},
       {"models_loaded", options.modelsLoaded},
       {"unknown_config_keys", cfg.unknownKeys}});
}

int runLabSession(const trech::RunOptions& options, int argc, char** argv) {
  trech::TrechConfig cfg;
  // Scenario-backed lab: the scenario's hooks drive every batch, and `reload` / `params`
  // re-evaluate it between batches on the same Geant4 kernel.
  std::unique_ptr<trech::LabScriptHost> script;
  // A lab that stops before its first batch writes provenance (`run_failed`) the way
  // `trech run` does: the stage it reached, the config once known and the failed generation's
  // `lab_script` identity. Then the error propagates as before.
  RunFailureContext failure;
  nlohmann::json failedScript;
  auto writeLabFailure = [&](const std::exception& error) {
    writeRunFailure(failure, options, script ? script->runtime() : nullptr, error.what(),
                    failedScript.is_null() ? nullptr : &failedScript);  // also traces the error
  };
  auto failSetup = [&](const std::exception& error) {
    if (trech::provenanceRecordsWritten() == 0) {
      writeLabFailure(error);
    } else {
      trech::trace::record(trech::trace::Level::Info, "run", "error", {{"what", error.what()}});
    }
    std::cerr << "TRECH error: " << error.what() << "\n";
    return 1;
  };
  try {
    if (!options.experimentPath.empty()) {
      script = std::make_unique<trech::LabScriptHost>(
          options.experimentPath, options.scriptParameterOverrides, options.strictConfig);
      std::optional<trech::LabScriptCandidate> candidate;
      try {
        candidate.emplace(script->prepare());
      } catch (...) {
        const auto& attempt = script->lastAttempt();
        failure.stage = attempt.stage;
        failure.configJson = attempt.configJson;
        failure.config = attempt.config;
        failedScript = attempt.identity;
        script.reset();  // the stable runtime never received this generation: no models loaded
        throw;
      }
      warnIgnoredInitPaths(candidate->init);
      cfg = candidate->config;
      failure.stage = "prepare";
      failure.configJson = trech::configToJsonString(cfg);
      failure.config = cfg;
      script->commit(std::move(*candidate));
      failedScript = script->identity();
      warnUnknownConfigKeys(cfg, options);
    } else if (!options.configPath.empty()) {
      failure.stage = "config";
      failure.configJson = readFileContents(options.configPath);
      cfg = trech::configFromJsonString(failure.configJson);
      failure.stage = "prepare";
      failure.config = cfg;
      warnUnknownConfigKeys(cfg, options);
    }
    cfg.lab.enable = true;
    if (cfg.lab.mode.empty() || cfg.lab.mode == "scenario") {
      cfg.lab.mode = "realtime";
    }
    trech::applyRunOverrides(cfg, options);
    failure.config = cfg;
  } catch (const std::exception& error) {
    return failSetup(error);
  }

  traceRunStart("lab", cfg, options);
  failure.stage = "geant4";
  std::optional<trech::LabSession> sessionStorage;
#ifdef TRECH_HAS_GEANT4
  std::optional<trech::GeantLabRunner> geantRunnerStorage;
#endif
  try {
    sessionStorage.emplace(cfg, options.strictConfig, script != nullptr);
#ifdef TRECH_HAS_GEANT4
    trech::RunOptions labRunOptions = options;
    // A stable address: reloads swap a re-evaluated runtime into it between batches.
    labRunOptions.hookRuntime = script ? script->runtime() : nullptr;
    labRunOptions.experimentPath.clear();
    geantRunnerStorage.emplace(std::move(labRunOptions), argc, argv);
#endif
  } catch (const std::exception& error) {
    return failSetup(error);
  }
  trech::LabSession& session = *sessionStorage;
  if (script) session.setScriptStatus(script->status());
  // `--patches`: earlier patches (Studio's restart handshake) applied as `patch` commands before
  // the first batch, so this kernel is built from the patched config and later re-evaluations
  // replay them.
  if (!options.labPatchesPath.empty()) {
    try {
      const auto patches = nlohmann::json::parse(readFileContents(options.labPatchesPath));
      const auto list = patches.is_array() ? patches : nlohmann::json::array({patches});
      for (const auto& patch : list) {
        if (!patch.is_object()) throw std::runtime_error("--patches must hold JSON objects");
        const auto applied = session.applyCommandJson(nlohmann::json{{"action", "patch"}, {"patch", patch}}.dump());
        if (!applied.ok) throw std::runtime_error("--patches: " + applied.message);
        warnIgnoredConfigKeys(applied.ignoredConfigKeys);
      }
      failure.config = session.config();
      failure.configJson = trech::configToJsonString(session.config());
      std::cout << "Applied " << list.size() << " patch(es) from " << options.labPatchesPath << ".\n";
    } catch (const std::exception& error) {
      return failSetup(error);
    }
  }
#ifdef TRECH_HAS_GEANT4
  trech::GeantLabRunner& geantRunner = *geantRunnerStorage;
#endif
  std::ifstream commandFile;
  std::istream* input = &std::cin;
  const bool interactive = options.commandsPath.empty();
  if (!options.commandsPath.empty()) {
    commandFile.open(options.commandsPath);
    if (!commandFile) {
      std::cerr << "TRECH error: cannot open command file: "
                << options.commandsPath << "\n";
      return 1;
    }
    input = &commandFile;
  } else {
    std::cout << "TRECH lab session started. Enter JSON commands or use "
                 "{\"action\":\"help\"}.\n";
  }
  if (script) {
    std::cout << script->status().dump() << "\n";
  }

  // Transactional: evaluate beside the active runtime, check the kernel, then swap. Returns
  // the refusal, or "" once the new generation is active. A refusal because the new config
  // needs a fresh Geant4 kernel also prints a `lab_restart_required` status (Studio restarts
  // the session with the same parameters and patches).
  auto reloadScript = [&](const nlohmann::json& changes, const std::string& trigger) -> std::string {
    try {
      auto candidate = script->prepare(changes);
      auto next = session.rebasedConfig(candidate.config);
      trech::applyCaptureOverrides(next, options);
#ifdef TRECH_HAS_GEANT4
      if (!geantRunner.accepts(next)) {
        std::cout << nlohmann::json{{"phase", "lab_restart_required"}, {"trigger", trigger},
                                    {"changes", changes}}.dump() << "\n";
        throw std::runtime_error(
            "the re-evaluated scenario changes initialized Geant4 state (geometry, beam, "
            "physics, scoring, output, models or the set of registered hooks); restart the "
            "lab session to use it. The previous script stays active.");
      }
#endif
      warnIgnoredInitPaths(candidate.init);
      script->commit(std::move(candidate), trigger);
      session.adoptConfig(std::move(next));
      warnIgnoredConfigKeys(session.config().unknownKeys);
      session.setScriptStatus(script->status());
      std::cout << "Scenario re-evaluated (script generation " << script->generation()
                << ", " << trigger << ").\n"
                << script->status().dump() << "\n";
      return {};
    } catch (const std::exception& error) {
      return error.what();
    }
  };

  std::string line;
  while (true) {
    if (interactive) {
      std::cout << "trech-lab> " << std::flush;
    }
    if (!std::getline(*input, line)) {
      break;
    }
    const auto first = line.find_first_not_of(" \t\r\n");
    if (first == std::string::npos || line[first] == '#') {
      continue;
    }

    const auto result = session.applyCommandJson(line);
    if (!result.ok) {
      std::cerr << "lab error: " << result.message << "\n";
      if (!interactive) {
        return 1;
      }
      continue;
    }

    warnIgnoredConfigKeys(result.ignoredConfigKeys);
    if (!result.message.empty()) {
      std::cout << result.message << "\n";
    }
    if (result.patched) {
      // Whether the next batch can run on this kernel (event count, seed and planner changes
      // can) or needs a restart (geometry, beam, physics, scoring, output, models).
      bool restart = false;
#ifdef TRECH_HAS_GEANT4
      restart = !geantRunner.accepts(session.config());
#endif
      std::cout << nlohmann::json{{"phase", "lab_patch"}, {"changed", result.patchChanged},
                                  {"patches", session.patchCount()}, {"restart_required", restart}}.dump()
                << "\n";
    }
    if (result.hasSnapshot) {
      std::cout << result.snapshotJson << "\n";
    }

    if (result.requestScriptReload) {
      const auto trigger = result.scriptParameterChanges.empty() ? "reload" : "params";
      const auto error = reloadScript(result.scriptParameterChanges, trigger);
      if (!error.empty()) {
        std::cerr << "lab error: re-evaluation refused: " << error << "\n";
        if (!interactive) {
          return 1;
        }
        continue;
      }
    }

    if (result.requestSimulation && script && options.labWatch) {
      // A watched edit is picked up before the batch. A refused edit is reported once and the
      // batch runs on the previous script, in a command file too: nothing asked for it.
      const auto fingerprint = script->changedSourceFingerprint();
      if (!fingerprint.empty()) {
        const auto error = reloadScript(nlohmann::json::object(), "watch");
        if (!error.empty()) {
          script->refuseWatchedEdit(fingerprint);
          std::cerr << "lab error: watched edit refused, the previous script stays active: "
                    << error << "\n";
        }
      }
    }

    if (result.requestSimulation) {
#ifdef TRECH_HAS_GEANT4
      const auto started = std::chrono::steady_clock::now();
      int code = 0;
      try {
        if (script) script->prepareBatch(geantRunner.batchMetadata());
        code = geantRunner.run(session.config());
        if (script) script->batchCompleted();
      } catch (const std::exception& error) {
        // A refused geometry (geometry.refuseOn) or a restart-required patch
        // fails this batch only: an interactive session (Studio) stays up and
        // later batches on a refused kernel are refused again; a command file
        // stops with exit 1 as before. A batch that fails before the session wrote
        // any provenance (Geant4 refused the setup of the first batch) writes
        // `run_failed`; once a batch wrote records, they identify the session and a
        // later failure adds none, as in `trech run`.
        if (trech::provenanceRecordsWritten() == 0) {
          failure.config = session.config();
          failure.configJson = trech::configToJsonString(session.config());
          if (script) failedScript = script->identity();
          writeLabFailure(error);
        }
        std::cerr << "lab error: " << error.what() << "\n";
        if (!interactive) {
          return 1;
        }
        continue;
      }
      const auto ended = std::chrono::steady_clock::now();
      const double wallSeconds =
          std::chrono::duration<double>(ended - started).count();
      session.observeSimulation(wallSeconds);
      // Machine-readable feedback for Studio: actual precision/throughput and
      // the online timing estimate that will select the next omitted count.
      std::cout << session.roundTelemetryJson() << "\n";
      if (code != 0) {
        return code;
      }
#else
      std::cout << "simulate requested but Geant4 is disabled.\n";
#endif
    }

    if (!result.continueSession) {
      break;
    }
  }

  return 0;
}

} // namespace

int main(int argc, char** argv) {
  trech::RunOptions options = trech::parseRunOptions(argc, argv);
  if (options.showHelp || !options.valid) {
    if (!options.error.empty()) {
      std::cerr << "Error: " << options.error << "\n";
    }
    std::cerr << trech::runUsage();
    return options.valid ? 0 : 2;
  }

  // The trace covers run, lab and arch (inspect/budget stay silent). Its run-end summary is
  // written however the command ends, including on an error.
  struct TraceFinish {
    ~TraceFinish() { trech::trace::finish(); }
  } traceFinish;
  try {
    if (options.command == trech::CliCommand::Run || options.command == trech::CliCommand::Lab ||
        options.command == trech::CliCommand::Arch) {
      trech::configureTraceFromOptions(options);
    }
    if (!options.jsEngine.empty()) {
      trech::JsRuntime::setDefaultEngine(trech::parseJsEngine(options.jsEngine));
    }
    if (options.command == trech::CliCommand::Lab) {
      return runLabSession(options, argc, argv);
    }
    if (options.command == trech::CliCommand::Engines) {
      // Which JavaScript engines this binary can run, each with its identity, and the one a run
      // uses when no --js-engine is given ($TRECH_JS_ENGINE, else the build default). Studio
      // builds its engine selector from this.
      nlohmann::json available = nlohmann::json::array();
      nlohmann::json identities = nlohmann::json::object();
      for (const auto engine : {trech::JsEngine::QuickJs, trech::JsEngine::V8}) {
        if (!trech::JsRuntime::engineAvailable(engine)) continue;
        available.push_back(trech::jsEngineName(engine));
        identities[trech::jsEngineName(engine)] = trech::JsRuntime(engine).engineIdentity();
      }
      nlohmann::json out = {{"schema", "trech_js_engines_v1"}, {"available", available}, {"identity", identities}};
      try {
        out["default"] = trech::jsEngineName(trech::JsRuntime::defaultEngine());
      } catch (const std::exception& error) {
        out["default"] = nullptr;
        out["default_error"] = error.what();
      }
      std::cout << out.dump(2) << "\n";
      return 0;
    }
    if (options.command == trech::CliCommand::Budget) {
      const auto& budget = trech::ml::hostComputeBudget();
      const auto capacity = trech::ml::learnerCapacity(
          budget, static_cast<std::size_t>(options.budgetFeatures), static_cast<std::size_t>(options.budgetTargets));
      nlohmann::json out = {{"budget", budget.toJson()},
                            {"features", options.budgetFeatures},
                            {"targets", options.budgetTargets},
                            {"capacity", capacity.toJson()}};
      std::cout << out.dump(2) << "\n";
      return 0;
    }
    if (options.command == trech::CliCommand::Arch) {
      auto job = trech::ml::loadArchitectureJob(options.experimentPath);
      if (!options.archGenerator.empty()) job.generator = options.archGenerator;
      if (!options.archPython.empty()) job.python = options.archPython;
      const auto outcome = trech::ml::ArchitectureGenerator::generate(job, options.outputDir);
      nlohmann::json summary = {{"generator", outcome.generator},
                                {"model", outcome.modelPath},
                                {"reason", outcome.reason},
                                {"outcome", outcome.outcomePath},
                                {"classic", outcome.outcome.at("classic").at("reference")},
                                {"evolvo", outcome.outcome.at("evolvo").value("status", std::string("not attempted"))}};
      std::cout << summary.dump(2) << "\n";
      return outcome.ok ? 0 : 1;
    }

    trech::JsRuntime js;
    RunFailureContext failure;
    try {
      js.setScriptParameterOverrides(options.scriptParameterOverrides);
      if (options.refinement > 0.0) js.setPrecisionRefinement(options.refinement);
      const std::string cfgJson = js.evalExperimentAndGetConfigJson(options.experimentPath);
      failure.configJson = cfgJson;
      failure.stage = "config";
      if (options.command == trech::CliCommand::Inspect) {
        nlohmann::json inspection;
        inspection["config"] = nlohmann::json::parse(cfgJson);
        inspection["parameters"] = nlohmann::json::parse(js.scriptParametersJson());
        inspection["authoring"] = nlohmann::json::parse(js.authoringMetadataJson());
        // Inspect does not require a parseable config; report unknown keys when
        // it is, and the located parse error (config_error) when it is not.
        try {
          const auto parsed = trech::configFromJsonString(cfgJson);
          if (!parsed.unknownKeys.empty()) {
            inspection["config_unknown_keys"] = parsed.unknownKeys;
          }
        } catch (const std::exception& error) {
          if (options.strictConfig) {
            throw;  // strict inspect requires a parseable config
          }
          inspection["config_error"] = error.what();
        }
        if (options.strictConfig && inspection.contains("config_unknown_keys")) {
          trech::requireNoUnknownConfigKeys(
              trech::configFromJsonString(cfgJson));  // throws, naming the keys
        }
        std::cout << inspection.dump() << "\n";
        return 0;
      }
      trech::TrechConfig& cfg = failure.config.emplace(trech::configFromJsonString(cfgJson));
      warnUnknownConfigKeys(cfg, options);
      failure.stage = "on_init";
      trech::HookRuntimeContext initContext;
      initContext.seed = cfg.run.seed;
      initContext.nEvents = cfg.run.nEvents;
      initContext.determinismMode = cfg.determinism.mode;
      initContext.maxEmitsPerCallback = cfg.hooks.maxEmitsPerCallback;
      initContext.maxEmitPayloadBytes = cfg.hooks.maxEmitPayloadBytes;
      const auto initReport = js.dispatchHook("onInit", initContext, &cfg, true);
      options.hookInitDispatched = true;
      failure.stage = "prepare";
      options.hookInitPatchCount = initReport.patchApplied ? 1 : 0;
      options.hookInitIgnoredPatchPaths = initReport.ignoredPatchPaths;
      for (const auto& path : initReport.ignoredPatchPaths) {
        std::cerr << "TRECH hooks: onInit override '" << path
                  << "' was not applied (not a patchable field, or wrong type)\n";
      }
      if (options.strictConfig && !initReport.ignoredPatchPaths.empty()) {
        throw std::invalid_argument("--strict-config: onInit override has " +
                                    std::to_string(initReport.ignoredPatchPaths.size()) +
                                    " path(s) that were not applied");
      }
      options.hookInitEmitCount = static_cast<int>(initReport.emitCount);
      options.hookInitEmitDroppedCount =
          static_cast<int>(initReport.emitDroppedCount);
      options.hookInitPredictCount = static_cast<int>(initReport.predictCount);
      options.hookInitOutOfDomainCount =
          static_cast<int>(initReport.outOfDomainCount);
      options.hookInitNonFiniteStepCount = static_cast<int>(initReport.nonFiniteStepCount);
      options.modelsLoaded = js.loadedModelNames();
      trech::applyRunOverrides(cfg, options);
      options.hookRuntime = &js;
      traceRunStart("run", cfg, options);
      failure.stage = "geant4";

#ifdef TRECH_HAS_GEANT4
      return trech::runGeant4(cfg, options, argc, argv);
#else
      std::cout << "Config parsed OK (Geant4 disabled)\n";
      return 0;
#endif
    } catch (const std::exception& ex) {
      if (options.command != trech::CliCommand::Run || trech::provenanceRecordsWritten() > 0) throw;
      writeRunFailure(failure, options, &js, ex.what());  // also writes the trace error record
      std::cerr << "TRECH error: " << ex.what() << "\n";
      return 1;
    }
  } catch (const std::exception& ex) {
    trech::trace::record(trech::trace::Level::Info, "run", "error", {{"what", ex.what()}});
    std::cerr << "TRECH error: " << ex.what() << "\n";
    return 1;
  }
}
