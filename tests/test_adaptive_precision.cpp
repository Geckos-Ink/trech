#include "TemporaryDirectory.hpp"

#include "trech/core/Config.hpp"
#include "trech/core/RunOptions.hpp"
#include "trech/core/PrecisionTarget.hpp"
#include "trech/core/SimulationBudget.hpp"
#include "trech/js/JsRuntime.hpp"

#include <cmath>
#include <cstdio>
#include <vector>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <nlohmann/json.hpp>

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

int main() {
  try {
    trech::SimulationBudget budget(1.0);
    budget.begin();
    require(!budget.observeElapsed(0.2), "first event should leave room");
    require(budget.observeElapsed(0.85), "next event should not fit");
    require(budget.observeElapsed(std::numeric_limits<double>::quiet_NaN()), "invalid observation must not reset budget");
    budget.begin();
    require(!budget.exhausted(), "new run must reset budget");
    require(budget.observeElapsed(2.0), "one atomic event may exceed budget");
    // Precision target: the relative standard error of the mean, the same estimator as the run's
    // system_event_edep_stderr_mev (sample variance / n).
    {
      trech::PrecisionTarget target(0.1, 3);
      target.begin();
      require(std::isinf(target.relativeStderr()), "no estimate before two events");
      const std::vector<double> values = {1.0, 1.2, 0.8, 1.1, 0.9};
      double sum = 0.0;
      for (std::size_t i = 0; i < values.size(); ++i) {
        const bool reached = target.observe(values[i]);
        sum += values[i];
        const double n = static_cast<double>(i + 1);
        double ss = 0.0;
        for (std::size_t k = 0; k <= i; ++k) ss += (values[k] - sum / n) * (values[k] - sum / n);
        if (i >= 1) {
          const double direct = std::sqrt(ss / (n - 1.0) / n) / (sum / n);
          require(std::fabs(target.relativeStderr() - direct) < 1e-14, "Welford must match the direct estimator");
        }
        // 0.1 needs the third event (min_events) and a small enough spread.
        require(reached == (i >= 2 && target.relativeStderr() <= 0.1), "reached follows min events and target");
      }
      require(target.reached() && target.events() == 5, "target stays reached");
      require(target.observe(std::numeric_limits<double>::quiet_NaN()) && target.events() == 5,
              "a non-finite tally is not evidence");
      target.begin();
      require(!target.reached() && target.events() == 0, "a new run resets the target");
      for (int i = 0; i < 50; ++i) target.observe(0.0);
      require(!target.reached() && std::isinf(target.relativeStderr()), "a zero mean never reaches the target");
    }
    {
      auto with = trech::configFromJsonString(R"({"run":{"precisionTarget":{"relativeStderr":0.02,"minEvents":50}}})");
      require(with.run.precisionRelativeStderr == 0.02 && with.run.precisionMinEvents == 50, "target parses");
      auto again = trech::configFromJsonString(trech::configToJsonString(with));
      require(again.run.precisionRelativeStderr == 0.02 && again.run.precisionMinEvents == 50, "target round trips");
      require(with.unknownKeys.empty(), "target keys are known");
      for (const char* bad : {R"({"run":{"precisionTarget":{"relativeStderr":0}}})",
                              R"({"run":{"precisionTarget":{"relativeStderr":1.5}}})",
                              R"({"run":{"precisionTarget":{"relativeStderr":0.1,"minEvents":1}}})",
                              R"({"run":{"precisionTarget":0.1}})"}) {
        bool refused = false;
        try { trech::configFromJsonString(bad); } catch (const std::exception&) { refused = true; }
        require(refused, "invalid precision targets are refused");
      }
      // Strict mode keeps the target (the serial stop replays); more than one thread is refused.
      trech::RunOptions none;
      trech::applyRunOverrides(with, none);
      require(with.run.threads == 0, "a precision target does not rewrite the config's threads");
      with.run.threads = 4;
      bool refused = false;
      try { trech::applyRunOverrides(with, none); } catch (const std::exception&) { refused = true; }
      require(refused, "a multi-threaded precision target is refused");
      trech::RunOptions flag;
      flag.precisionRelativeStderr = 0.05;
      auto plain = trech::configFromJsonString("{}");
      trech::applyRunOverrides(plain, flag);
      require(plain.run.precisionRelativeStderr == 0.05 && plain.run.precisionMinEvents == 30,
              "--precision-target sets the target with the default minimum");
      // A volume tally (2026-12-01) round trips, stays out of total-deposit configs, and must
      // name a scoreEdep volume of the geometry.
      require(!nlohmann::json::parse(trech::configToJsonString(with))["run"]["precisionTarget"].contains("volume"),
              "a total-deposit target serializes no volume");
      const char* scored = R"({"run":{"precisionTarget":{"relativeStderr":0.1,"volume":"slab"}},
        "geometry":{"volumes":[{"name":"slab","material":"G4_WATER","scoreEdep":true,
          "shape":{"type":"box","sizeMm":[1,1,1]},"placement":{"parent":"world"}}]}})";
      auto volume = trech::configFromJsonString(scored);
      require(volume.run.precisionVolume == "slab" && volume.unknownKeys.empty(), "volume target parses");
      auto volumeAgain = trech::configFromJsonString(trech::configToJsonString(volume));
      require(volumeAgain.run.precisionVolume == "slab", "volume target round trips");
      trech::applyRunOverrides(volume, none);
      bool refusedVolume = false;
      try {
        auto bad = trech::configFromJsonString(R"({"run":{"precisionTarget":{"relativeStderr":0.1,"volume":"slab"}}})");
        trech::applyRunOverrides(bad, none);
      } catch (const std::exception&) { refusedVolume = true; }
      require(refusedVolume, "a volume target naming no scored volume is refused");
      bool refusedEmpty = false;
      try {
        trech::configFromJsonString(R"({"run":{"precisionTarget":{"relativeStderr":0.1,"volume":""}}})");
      } catch (const std::exception&) { refusedEmpty = true; }
      require(refusedEmpty, "an empty volume name is refused");
      // A transmitted-fraction tally (2026-12-02) round trips by name; the deposit names normalise
      // away so a config that spells out the default keeps the default's bytes.
      auto fraction = trech::configFromJsonString(
          R"({"run":{"precisionTarget":{"relativeStderr":0.1,"tally":"primaries_transmitted_fraction"}}})");
      require(fraction.run.precisionTally == "primaries_transmitted_fraction" && fraction.unknownKeys.empty(),
              "a transmitted-fraction tally parses");
      require(trech::configFromJsonString(trech::configToJsonString(fraction)).run.precisionTally ==
                  "primaries_transmitted_fraction",
              "a transmitted-fraction tally round trips");
      auto spelled = trech::configFromJsonString(
          R"({"run":{"precisionTarget":{"relativeStderr":0.05,"tally":"event_edep_mev"}}})");
      require(spelled.run.precisionTally.empty() &&
                  !nlohmann::json::parse(trech::configToJsonString(spelled))["run"]["precisionTarget"].contains("tally"),
              "an explicit total-deposit tally serializes like the default");
      for (const char* bad : {R"({"run":{"precisionTarget":{"relativeStderr":0.1,"tally":"photons"}}})",
                              R"({"run":{"precisionTarget":{"relativeStderr":0.1,"tally":"volume_event_edep_mev"}}})",
                              R"({"run":{"precisionTarget":{"relativeStderr":0.1,"volume":"slab","tally":"event_edep_mev"}}})",
                              R"({"run":{"precisionTarget":{"relativeStderr":0.1,"volume":"slab","tally":"primaries_transmitted_fraction"}}})"}) {
        bool refusedTally = false;
        try { trech::configFromJsonString(bad); } catch (const std::exception&) { refusedTally = true; }
        require(refusedTally, (std::string("an inconsistent tally is refused: ") + bad).c_str());
      }
      trech::RunOptions volumeFlag;
      volumeFlag.precisionVolume = "slab";
      bool refusedFlag = false;
      try { trech::applyRunOverrides(fraction, volumeFlag); } catch (const std::exception&) { refusedFlag = true; }
      require(refusedFlag, "--precision-volume on a transmitted-fraction tally is refused");
      // The uncollided fraction (2026-12-02) is kept by name too, and --precision-tally overrides
      // the config's tally through the same normaliser.
      require(trech::configFromJsonString(
                  R"({"run":{"precisionTarget":{"relativeStderr":0.1,"tally":"primaries_uncollided_fraction"}}})")
                      .run.precisionTally == "primaries_uncollided_fraction",
              "an uncollided-fraction tally parses");
      trech::RunOptions tallyFlag;
      tallyFlag.precisionTally = "primaries_uncollided_fraction";
      auto flagged = trech::configFromJsonString(R"({"run":{"precisionTarget":{"relativeStderr":0.1}}})");
      trech::applyRunOverrides(flagged, tallyFlag);
      require(flagged.run.precisionTally == "primaries_uncollided_fraction", "--precision-tally sets the tally");
      trech::RunOptions depositFlag;
      depositFlag.precisionTally = "event_edep_mev";
      trech::applyRunOverrides(flagged, depositFlag);
      require(flagged.run.precisionTally.empty(), "--precision-tally event_edep_mev restores the default");
      for (const char* bad : {"photons", "volume_event_edep_mev"}) {
        trech::RunOptions badFlag;
        badFlag.precisionTally = bad;
        bool refusedBad = false;
        try { trech::applyRunOverrides(flagged, badFlag); } catch (const std::exception&) { refusedBad = true; }
        require(refusedBad, (std::string("--precision-tally ") + bad + " is refused").c_str());
      }
      // The volume-hit fraction (2026-12-02) needs a volume, keeps it, and round trips.
      auto hit = trech::configFromJsonString(
          R"({"run":{"precisionTarget":{"relativeStderr":0.1,"volume":"slab","tally":"volume_hit_fraction"}}})");
      require(hit.run.precisionTally == "volume_hit_fraction" && hit.run.precisionVolume == "slab",
              "a volume-hit tally parses with its volume");
      auto hitJson = nlohmann::json::parse(trech::configToJsonString(hit))["run"]["precisionTarget"];
      require(hitJson.value("tally", "") == "volume_hit_fraction" && hitJson.value("volume", "") == "slab",
              "a volume-hit tally round trips");
      bool refusedHit = false;
      try {
        trech::configFromJsonString(R"({"run":{"precisionTarget":{"relativeStderr":0.1,"tally":"volume_hit_fraction"}}})");
      } catch (const std::exception&) { refusedHit = true; }
      require(refusedHit, "a volume-hit tally without a volume is refused");
      bool refusedNoTarget = false;
      try {
        auto none2 = trech::configFromJsonString("{}");
        trech::applyRunOverrides(none2, tallyFlag);
      } catch (const std::exception&) { refusedNoTarget = true; }
      require(refusedNoTarget, "--precision-tally without a target is refused");
    }
    auto original = nlohmann::json::parse(trech::configToJsonString(trech::TrechConfig{}));
    require(!original["run"].contains("timeBudgetSeconds"), "default config hash changed");
    require(!original["run"].contains("precisionTarget"), "default config hash changed by the precision target");
    auto cfg = trech::configFromJsonString(R"({"run":{"timeBudgetSeconds":0.5},"determinism":{"mode":"predictive"}})");
    trech::RunOptions options;
    trech::applyRunOverrides(cfg, options);
    require(cfg.run.threads == 1, "timed run must record serial work");
    require(trech::configFromJsonString(trech::configToJsonString(cfg)).run.timeBudgetSeconds == 0.5,
            "budget must round trip");
    cfg.determinism.mode = "strict";
    bool rejected = false;
    try { trech::applyRunOverrides(cfg, options); } catch (...) { rejected = true; }
    require(rejected, "strict timed run must be rejected");

    const trech::test::TemporaryDirectory directory;
    const std::string path = (directory.path() / "adaptive_precision_test.js").string();
    const auto modelPath = directory.path() / "adaptive_stage.json";
    {
      std::ofstream f(path);
      f << "TRECH_INCLUDE(" << nlohmann::json(std::string(TRECH_SOURCE_DIR) + "/js/trech_helpers.js").dump() << ");\n"
           "const p = TRECH_HELPERS.precision.resolve({axes:["
           "{name:'samples',role:'statistical',balanced:10,min:1,max:1000,integer:true},"
           "{name:'step',role:'temporal',balanced:1,direction:'lower_is_finer'}]});"
           "TRECH_CONFIG = {precision:p.config,run:{nEvents:p.value('samples')}};";
    }
    trech::JsRuntime js;
    js.setPrecisionRefinement(3.125);
    const auto resolved = trech::configFromJsonString(js.evalExperimentAndGetConfigJson(path));
    std::remove(path.c_str());
    require(resolved.run.nEvents == 31, "fractional factor must refine counts");
    require(resolved.precision.profile == "custom", "continuous factor must be labelled custom");
    require(resolved.precision.axes.at(1).value == 0.32, "steps must refine in the opposite direction");
    {
      std::ofstream f(path);
      f << "TRECH_CONFIG = {};";
    }
    trech::JsRuntime unsupported;
    unsupported.setPrecisionRefinement(2.0);
    rejected = false;
    try { unsupported.evalExperimentAndGetConfigJson(path); } catch (...) { rejected = true; }
    std::remove(path.c_str());
    require(rejected, "unsupported refinement must not silently succeed");
    {
      std::ofstream model(modelPath);
      model << R"({"model":"generic_surrogate_v1","input_features":["x"],"output_features":["x"],"layers":[{"weights":[[1]],"bias":[1],"activation":"none"}]})";
    }
    {
      std::ofstream script(path);
      script << R"(TRECH_CONFIG = {models:[{name:'a',path:'adaptive_stage.json',scale:'nano'},{name:'b',path:'adaptive_stage.json',scale:'macro'}]};
        TRECH_HOOKS = {onEventEnd(ctx) {ctx.emit('limited',ctx.cascade({x:1},null,{maxStages:1}).__cascade);}};)";
    }
    trech::JsRuntime limited;
    auto limitedConfig = trech::configFromJsonString(limited.evalExperimentAndGetConfigJson(path));
    trech::HookRuntimeContext context;
    context.determinismMode = "predictive";
    const auto report = limited.dispatchHook("onEventEnd", context, &limitedConfig, false);
    auto emits = limited.takeEmittedRecords();
    require(report.predictCount == 1 && emits.size() == 1, "JS stage budget must count only executed predictions");
    const auto payload = nlohmann::json::parse(emits.at(0).payloadJson);
    require(payload.at("stagesLimited") == 1 && payload.at("stopReason") == "stage_budget", "JS must disclose limited depth");
    context.determinismMode = "strict";
    // Strict returns null before either model or limit evaluation; the hook's
    // attempt to access null throws, and still consumes no inference.
    try { limited.dispatchHook("onEventEnd", context, &limitedConfig, false); } catch (...) {}
    require(limited.totalPredictCount() == 1, "strict mode must not run bounded inference");
    std::remove(path.c_str());
    std::filesystem::remove(modelPath);
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
  }
}
