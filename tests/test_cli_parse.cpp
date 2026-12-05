#include "trech/core/RunOptions.hpp"
#include "trech/core/Config.hpp"

#include <iostream>
#include <string>

namespace {

int expect(bool condition, const char* message) {
  if (!condition) {
    std::cerr << message << "\n";
    return 1;
  }
  return 0;
}

} // namespace

int main() {
  const char* argv1[] = {
      "trech",
      "run",
      "exp.js",
      "--seed",
      "123",
      "--events",
      "5",
      "--output",
      "out",
      "--macro",
      "run.mac",
      "--ui"};
  int argc1 = static_cast<int>(sizeof(argv1) / sizeof(argv1[0]));
  auto options1 = trech::parseRunOptions(argc1, const_cast<char**>(argv1));
  if (expect(options1.valid, "Expected options to be valid.")) {
    return 1;
  }
  if (expect(options1.command == trech::CliCommand::Run, "Expected run command mode.")) {
    return 1;
  }
  if (expect(options1.experimentPath == "exp.js", "Experiment path mismatch.")) {
    return 1;
  }
  if (expect(options1.macroPath == "run.mac", "Macro path mismatch.")) {
    return 1;
  }
  if (expect(options1.outputDir == "out", "Output dir mismatch.")) {
    return 1;
  }
  if (expect(options1.hasSeedOverride && options1.seedOverride == 123, "Seed override mismatch.")) {
    return 1;
  }
  if (expect(options1.hasEventOverride && options1.eventOverride == 5, "Event override mismatch.")) {
    return 1;
  }
  if (expect(options1.enableUi, "Expected UI flag to be enabled.")) {
    return 1;
  }

  const char* argvInspect[] = {"trech", "inspect", "exp.js", "--param",
                               "temperature_k=310.5", "--param", "quality=\"fast\""};
  const int argcInspect = static_cast<int>(sizeof(argvInspect) / sizeof(argvInspect[0]));
  const auto inspect = trech::parseRunOptions(
      argcInspect, const_cast<char**>(argvInspect));
  if (expect(inspect.valid && inspect.command == trech::CliCommand::Inspect,
             "Expected inspect command mode.")) {
    return 1;
  }
  if (expect(inspect.scriptParameterOverrides.size() == 2,
             "Expected repeatable script parameter overrides.")) {
    return 1;
  }

  if (expect(!options1.strictConfig && !inspect.strictConfig,
             "--strict-config must be off by default.")) {
    return 1;
  }
  for (const char* command : {"run", "inspect", "lab"}) {
    const bool needsPath = std::string(command) != "lab";
    const char* argvStrict[] = {"trech", command, needsPath ? "exp.js" : "--strict-config",
                                "--strict-config"};
    const auto strict = trech::parseRunOptions(4, const_cast<char**>(argvStrict));
    if (expect(strict.valid && strict.strictConfig,
               "Expected --strict-config to parse for every command.")) {
      return 1;
    }
  }

  trech::TrechConfig cfg;
  trech::applyRunOverrides(cfg, options1);
  if (expect(cfg.run.seed == 123, "Seed override not applied.")) {
    return 1;
  }
  if (expect(cfg.run.nEvents == 5, "Event override not applied.")) {
    return 1;
  }

  const char* argv2[] = {"trech", "run", "exp.js", "--seed", "nope"};
  int argc2 = static_cast<int>(sizeof(argv2) / sizeof(argv2[0]));
  auto options2 = trech::parseRunOptions(argc2, const_cast<char**>(argv2));
  if (expect(!options2.valid, "Expected invalid options for bad seed.")) {
    return 1;
  }

  const char* argv3[] = {"trech", "lab", "--config", "lab_config.json",
                         "--commands", "commands.jsonl", "--events", "9",
                         "--seed", "77", "--output", "lab_out"};
  int argc3 = static_cast<int>(sizeof(argv3) / sizeof(argv3[0]));
  auto options3 = trech::parseRunOptions(argc3, const_cast<char**>(argv3));
  if (expect(options3.valid, "Expected lab options to be valid.")) {
    return 1;
  }
  if (expect(options3.command == trech::CliCommand::Lab, "Expected lab command mode.")) {
    return 1;
  }
  if (expect(options3.configPath == "lab_config.json", "Lab config path mismatch.")) {
    return 1;
  }
  if (expect(options3.commandsPath == "commands.jsonl", "Lab commands path mismatch.")) {
    return 1;
  }
  if (expect(options3.outputDir == "lab_out", "Lab output dir mismatch.")) {
    return 1;
  }
  if (expect(options3.hasEventOverride && options3.eventOverride == 9,
             "Lab events override mismatch.")) {
    return 1;
  }
  if (expect(options3.hasSeedOverride && options3.seedOverride == 77,
             "Lab seed override mismatch.")) {
    return 1;
  }

  const char* argv4[] = {"trech", "run", "exp.js", "--config", "lab.json"};
  int argc4 = static_cast<int>(sizeof(argv4) / sizeof(argv4[0]));
  auto options4 = trech::parseRunOptions(argc4, const_cast<char**>(argv4));
  if (expect(!options4.valid, "Expected --config to fail in run mode.")) {
    return 1;
  }

  const char* argv5[] = {"trech", "lab", "--commands"};
  int argc5 = static_cast<int>(sizeof(argv5) / sizeof(argv5[0]));
  auto options5 = trech::parseRunOptions(argc5, const_cast<char**>(argv5));
  if (expect(!options5.valid, "Expected missing --commands value to fail.")) {
    return 1;
  }

  const char* argv6[] = {"trech", "lab", "--ui"};
  int argc6 = static_cast<int>(sizeof(argv6) / sizeof(argv6[0]));
  auto options6 = trech::parseRunOptions(argc6, const_cast<char**>(argv6));
  if (expect(!options6.valid, "Expected --ui to fail in persistent lab mode.")) {
    return 1;
  }

  const char* argv7[] = {"trech", "lab", "--macro", "run.mac"};
  int argc7 = static_cast<int>(sizeof(argv7) / sizeof(argv7[0]));
  auto options7 = trech::parseRunOptions(argc7, const_cast<char**>(argv7));
  if (expect(!options7.valid, "Expected --macro to fail in persistent lab mode.")) {
    return 1;
  }

  const char* argv8[] = {"trech", "inspect", "exp.js", "--events", "2"};
  const int argc8 = static_cast<int>(sizeof(argv8) / sizeof(argv8[0]));
  if (expect(!trech::parseRunOptions(argc8, const_cast<char**>(argv8)).valid,
             "Expected --events to fail in inspect mode.")) {
    return 1;
  }

  // Observation-only 3D capture: a default run leaves viz untouched, --viz
  // enables the recorder, --viz-all adds non-optical tracks, and the cap is a
  // positive integer. Lab/inspect reject the flags.
  {
    trech::TrechConfig untouched;
    trech::applyRunOverrides(untouched, options1);
    if (expect(!untouched.viz.enable, "Default run must not enable viz capture.")) {
      return 1;
    }
    const char* argvViz[] = {"trech", "run", "exp.js", "--viz-all",
                             "--viz-max-trajectories", "64"};
    const int argcViz = static_cast<int>(sizeof(argvViz) / sizeof(argvViz[0]));
    const auto vizOptions = trech::parseRunOptions(argcViz, const_cast<char**>(argvViz));
    if (expect(vizOptions.valid && vizOptions.captureViz && vizOptions.captureVizNonOptical &&
                   vizOptions.captureVizMaxTrajectories == 64,
               "Expected --viz-all --viz-max-trajectories 64 to parse.")) {
      return 1;
    }
    trech::TrechConfig captured;
    trech::applyRunOverrides(captured, vizOptions);
    if (expect(captured.viz.enable && captured.viz.includeNonOptical &&
                   captured.viz.maxTrajectories == 64,
               "Expected --viz-all capture to enable non-optical recording.")) {
      return 1;
    }
    const char* argvOptical[] = {"trech", "run", "exp.js", "--viz"};
    const auto opticalOptions = trech::parseRunOptions(4, const_cast<char**>(argvOptical));
    trech::TrechConfig optical;
    optical.viz.maxTrajectories = 17;
    trech::applyRunOverrides(optical, opticalOptions);
    if (expect(optical.viz.enable && !optical.viz.includeNonOptical &&
                   optical.viz.maxTrajectories == 17,
               "Expected --viz to keep the scenario's own viz settings.")) {
      return 1;
    }
    const char* argvBadCap[] = {"trech", "run", "exp.js", "--viz-max-trajectories", "0"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(argvBadCap)).valid,
               "Expected a non-positive trajectory cap to fail.")) {
      return 1;
    }
    // A lab captures every batch (Studio's live viewport); inspect has nothing to capture.
    const char* argvLabViz[] = {"trech", "lab", "exp.js", "--viz-all", "--viz-max-trajectories", "32"};
    const auto labViz = trech::parseRunOptions(6, const_cast<char**>(argvLabViz));
    trech::TrechConfig labCaptured;
    trech::applyCaptureOverrides(labCaptured, labViz);
    if (expect(labViz.valid && labCaptured.viz.enable && labCaptured.viz.includeNonOptical &&
                   labCaptured.viz.maxTrajectories == 32,
               "Expected --viz-all to parse in lab mode and apply as a capture override.")) {
      return 1;
    }
    const char* argvInspectViz[] = {"trech", "inspect", "exp.js", "--viz"};
    if (expect(!trech::parseRunOptions(4, const_cast<char**>(argvInspectViz)).valid,
               "Expected --viz to fail in inspect mode.")) {
      return 1;
    }
    // --patches: lab only, with a value.
    const char* argvPatches[] = {"trech", "lab", "exp.js", "--patches", "p.json"};
    const auto patches = trech::parseRunOptions(5, const_cast<char**>(argvPatches));
    const char* argvRunPatches[] = {"trech", "run", "exp.js", "--patches", "p.json"};
    const char* argvNoPatches[] = {"trech", "lab", "exp.js", "--patches"};
    if (expect(patches.valid && patches.labPatchesPath == "p.json" &&
                   !trech::parseRunOptions(5, const_cast<char**>(argvRunPatches)).valid &&
                   !trech::parseRunOptions(4, const_cast<char**>(argvNoPatches)).valid,
               "Expected --patches to parse only in lab mode and to need a file.")) {
      return 1;
    }
  }

  {
    // Scenario-backed lab: `trech lab <experiment.js> [--param n=<json>]`.
    const char* labScenario[] = {"trech", "lab", "exp.js", "--param", "threshold=0.5",
                                 "--commands", "cmds.jsonl"};
    const auto parsed = trech::parseRunOptions(7, const_cast<char**>(labScenario));
    if (expect(parsed.valid && parsed.command == trech::CliCommand::Lab &&
                   parsed.experimentPath == "exp.js" && parsed.commandsPath == "cmds.jsonl" &&
                   parsed.scriptParameterOverrides.size() == 1,
               "Expected a scenario-backed lab with a TRECH_VALUE override.")) return 1;
    const char* labParamNoScenario[] = {"trech", "lab", "--param", "threshold=0.5"};
    if (expect(!trech::parseRunOptions(4, const_cast<char**>(labParamNoScenario)).valid,
               "Expected lab --param without a scenario to fail.")) return 1;
    const char* labBoth[] = {"trech", "lab", "exp.js", "--config", "lab.json"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(labBoth)).valid,
               "Expected a lab scenario plus --config to fail.")) return 1;
    const char* labPlain[] = {"trech", "lab", "--config", "lab.json"};
    const auto plain = trech::parseRunOptions(4, const_cast<char**>(labPlain));
    if (expect(plain.valid && plain.experimentPath.empty(),
               "Expected a config-only lab to keep an empty scenario path.")) return 1;
    const char* labWatch[] = {"trech", "lab", "exp.js", "--watch"};
    const auto watched = trech::parseRunOptions(4, const_cast<char**>(labWatch));
    if (expect(watched.valid && watched.labWatch && watched.experimentPath == "exp.js",
               "Expected a watched scenario-backed lab.")) return 1;
    if (expect(!plain.labWatch, "Expected --watch to be off by default.")) return 1;
    const char* labWatchConfig[] = {"trech", "lab", "--config", "lab.json", "--watch"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(labWatchConfig)).valid,
               "Expected --watch without a lab scenario to fail.")) return 1;
    const char* runWatch[] = {"trech", "run", "exp.js", "--watch"};
    if (expect(!trech::parseRunOptions(4, const_cast<char**>(runWatch)).valid,
               "Expected --watch outside lab mode to fail.")) return 1;
    // --js-engine: validated here, applied by the CLI (empty keeps TRECH_JS_ENGINE / build default).
    if (expect(plain.jsEngine.empty(), "Expected no --js-engine by default.")) return 1;
    const char* runV8[] = {"trech", "run", "exp.js", "--js-engine", "v8"};
    const auto v8 = trech::parseRunOptions(5, const_cast<char**>(runV8));
    if (expect(v8.valid && v8.jsEngine == "v8", "Expected --js-engine v8 to parse.")) return 1;
    const char* labQuickJs[] = {"trech", "lab", "exp.js", "--js-engine", "quickjs", "--watch"};
    const auto lab = trech::parseRunOptions(6, const_cast<char**>(labQuickJs));
    if (expect(lab.valid && lab.jsEngine == "quickjs" && lab.labWatch, "Expected a QuickJS lab.")) return 1;
    const char* badEngine[] = {"trech", "inspect", "exp.js", "--js-engine", "spidermonkey"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(badEngine)).valid,
               "Expected an unknown --js-engine to fail.")) return 1;
    const char* missingEngine[] = {"trech", "run", "exp.js", "--js-engine"};
    if (expect(!trech::parseRunOptions(4, const_cast<char**>(missingEngine)).valid,
               "Expected --js-engine without a value to fail.")) return 1;
  }

  {
    const char* args[] = {"trech", "run", "exp.js", "--refinement", "3.125", "--time-budget", "0.25"};
    const auto opts = trech::parseRunOptions(7, const_cast<char**>(args));
    if (expect(opts.valid && opts.refinement == 3.125 && opts.timeBudgetSeconds == 0.25,
               "Continuous precision and timing flags should parse")) return 1;
    for (const auto* invalid : {"nan", "inf", "-1", "0", "1oops"}) {
      const char* bad[] = {"trech", "run", "exp.js", "--refinement", invalid};
      if (expect(!trech::parseRunOptions(5, const_cast<char**>(bad)).valid,
                 "Invalid refinement must fail")) return 1;
    }
    const char* inspect[] = {"trech", "inspect", "exp.js", "--time-budget", "1"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(inspect)).valid,
               "Inspection must reject execution budgets")) return 1;
  }

  {
    const char* arch[] = {"trech", "arch", "job.json", "--output", "out", "--generator", "classic",
                          "--python", "/usr/bin/python3"};
    const auto parsed = trech::parseRunOptions(9, const_cast<char**>(arch));
    if (expect(parsed.valid && parsed.command == trech::CliCommand::Arch &&
                   parsed.experimentPath == "job.json" && parsed.outputDir == "out" &&
                   parsed.archGenerator == "classic" && parsed.archPython == "/usr/bin/python3",
               "arch must parse its job, output, generator and python")) return 1;
    const char* budget[] = {"trech", "budget", "--features", "5", "--targets", "3"};
    const auto parsedBudget = trech::parseRunOptions(6, const_cast<char**>(budget));
    if (expect(parsedBudget.valid && parsedBudget.command == trech::CliCommand::Budget &&
                   parsedBudget.budgetFeatures == 5 && parsedBudget.budgetTargets == 3,
               "budget must parse its learner shape")) return 1;
    const char* badBudget[] = {"trech", "budget", "--features", "0"};
    if (expect(!trech::parseRunOptions(4, const_cast<char**>(badBudget)).valid,
               "budget must reject a zero feature count")) return 1;
    const char* badGenerator[] = {"trech", "arch", "job.json", "--generator", "magic"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(badGenerator)).valid,
               "arch must reject unknown generators")) return 1;
    const char* autoGenerator[] = {"trech", "arch", "job.json", "--generator", "auto"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(autoGenerator)).valid,
               "arch must reject the removed auto (fallback) generator")) return 1;
    const char* runFlag[] = {"trech", "arch", "job.json", "--events", "5"};
    if (expect(!trech::parseRunOptions(5, const_cast<char**>(runFlag)).valid,
               "arch must reject run-only options")) return 1;
    const char* missing[] = {"trech", "arch"};
    if (expect(!trech::parseRunOptions(2, const_cast<char**>(missing)).valid,
               "arch needs a job path")) return 1;
  }

  return 0;
}
