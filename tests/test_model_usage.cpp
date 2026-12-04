// The engine-side model-usage journal (trech::recordModelUsage): which store a loaded model
// belongs to, the line appended to <store>/usage.jsonl, and every case that records nothing.
// tools/ml/test/ml.test.js checks that the store folds these lines into its index.
#include "trech/core/ModelUsage.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
void require(bool ok, const std::string& message) {
  if (!ok) throw std::runtime_error(message);
}
void writeText(const fs::path& file, const std::string& text, bool append = false) {
  fs::create_directories(file.parent_path());
  std::ofstream out(file, append ? std::ios::app : std::ios::trunc);
  out << text;
}
std::vector<nlohmann::json> journal(const fs::path& store) {
  std::vector<nlohmann::json> lines;
  std::ifstream in(store / "usage.jsonl");
  for (std::string line; std::getline(in, line);)
    if (!line.empty()) lines.push_back(nlohmann::json::parse(line));
  return lines;
}
std::string runEnd(const std::string& path, bool loaded, const std::string& extra = "") {
  return R"({"phase":"run_end","config_hash":"cafe",)" + extra +
         R"("model_artifacts":{"schema":"trech_model_artifacts_v1","models":[{"name":"demo","path":")" + path +
         R"(","loaded":)" + (loaded ? "true" : "false") +
         R"(,"sha256":)" + (loaded ? R"("aa11")" : "null") + "}]}}\n";
}
}  // namespace

int main() {
  try {
    std::random_device device;
    const fs::path root = fs::canonical(fs::temp_directory_path()) /
                          ("trech_model_usage_" + std::to_string(device()));
    const fs::path store = root / "store";
    writeText(store / "index.json", R"({"schema":"trech_model_registry_v1","models":{}})");
    const fs::path model = store / "checkpoints" / "demo" / "s1" / "v0001" / "model.json";
    writeText(model, "{}");
    writeText(root / "notastore" / "index.json", R"({"schema":"something_else"})");
    writeText(root / "notastore" / "m.json", "{}");

    require(trech::findModelStore(model.string()) == store.string(), "a checkpoint file resolves to its store");
    require(trech::findModelStore((root / "notastore" / "m.json").string()).empty(),
            "an index.json of another schema is not a store");
    require(trech::findModelStore("").empty(), "an empty path has no store");

    // A run that loaded the checkpoint by a scenario-relative path.
    const fs::path scenario = root / "scenario" / "demo.js";
    writeText(scenario, "// scenario\n");
    const std::string relative = fs::relative(model, scenario.parent_path()).generic_string();
    const fs::path run = root / "run";
    writeText(run / "trech_provenance.jsonl", R"({"phase":"run_start","config_hash":"cafe"})" "\n" +
                                                  runEnd(relative, true));
    auto result = trech::recordModelUsage(run.string(), scenario.string(), nullptr, nullptr);
    require(result.skipped.empty(), "recorded: " + result.skipped);
    require(result.models == 1 && result.stores.size() == 1 && result.stores[0] == store.string(),
            "one model recorded in its store");
    auto lines = journal(store);
    require(lines.size() == 1, "one journal line");
    const auto& line = lines[0];
    require(line["schema"] == "trech_model_usage_v1" && line["run"] == run.string() &&
                line["config_hash"] == "cafe" && line["models"][0]["sha256"] == "aa11",
            "the line names the run, its config and the loaded model");
    require(line["provenance_bytes"] == fs::file_size(run / "trech_provenance.jsonl"),
            "the line carries the provenance size the store matches touch --run against");
    require(line["nonce"].get<std::string>().size() == 32 && !line["at"].get<std::string>().empty(),
            "the line has a nonce and a time");

    // A second run appends; its nonce differs.
    trech::recordModelUsage(run.string(), scenario.string(), nullptr, nullptr);
    lines = journal(store);
    require(lines.size() == 2 && lines[0]["nonce"] != lines[1]["nonce"], "every run gets its own line");

    // Nothing is recorded when: switched off, nothing loaded, the run failed, or no store holds it.
    require(trech::recordModelUsage(run.string(), scenario.string(), nullptr, "off").skipped ==
                "disabled by TRECH_MODEL_USAGE", "TRECH_MODEL_USAGE=off disables it");
    const fs::path unloaded = root / "unloaded";
    writeText(unloaded / "trech_provenance.jsonl", runEnd(model.string(), false));
    require(trech::recordModelUsage(unloaded.string(), "", nullptr, nullptr).models == 0,
            "a model that did not load is not a use");
    const fs::path failed = root / "failed";
    writeText(failed / "trech_provenance.jsonl", runEnd(model.string(), true, R"("failure":{"stage":"run"},)"));
    require(trech::recordModelUsage(failed.string(), "", nullptr, nullptr).skipped == "the run failed",
            "a failed run is not a use");
    const fs::path elsewhere = root / "elsewhere";
    writeText(elsewhere / "trech_provenance.jsonl", runEnd((root / "notastore" / "m.json").string(), true));
    require(trech::recordModelUsage(elsewhere.string(), "", nullptr, nullptr).stores.empty(),
            "a model outside any store is not journalled");
    // ...unless TRECH_MODEL_STORE names a store: the store then matches by SHA-256 (a committed copy).
    result = trech::recordModelUsage(elsewhere.string(), "", store.string().c_str(), nullptr);
    require(result.stores.size() == 1 && journal(store).size() == 3, "TRECH_MODEL_STORE is journalled too");
    require(trech::recordModelUsage((root / "missing").string(), "", nullptr, nullptr).skipped ==
                "no provenance record", "no provenance, nothing recorded");

    fs::remove_all(root);
    std::printf("model usage journal contracts pass\n");
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
  }
}
