#include "trech/core/ModelUsage.hpp"

#include "trech/core/RunOptions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <system_error>

namespace trech {
namespace {
namespace fs = std::filesystem;

constexpr const char* kRegistrySchema = "trech_model_registry_v1";

bool isStoreDir(const fs::path& dir) {
  std::error_code ec;
  const fs::path index = dir / "index.json";
  if (!fs::is_regular_file(index, ec)) return false;
  std::ifstream in(index);
  if (!in) return false;
  try {
    const auto j = nlohmann::json::parse(in);
    return j.is_object() && j.value("schema", std::string()) == kRegistrySchema;
  } catch (...) {
    return false;
  }
}

fs::path absoluteNormal(const fs::path& path) {
  std::error_code ec;
  auto absolute = fs::absolute(path, ec);
  if (ec) absolute = path;
  auto canonical = fs::weakly_canonical(absolute, ec);
  return ec ? absolute.lexically_normal() : canonical;
}

// The last non-empty line of a file, read from its tail (provenance files grow with every run).
std::string lastLine(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return {};
  in.seekg(0, std::ios::end);
  std::streamoff end = in.tellg();
  std::string tail;
  const std::streamoff chunk = 1 << 16;
  while (end > 0) {
    const std::streamoff start = std::max<std::streamoff>(0, end - chunk);
    std::string block(static_cast<std::size_t>(end - start), '\0');
    in.seekg(start);
    in.read(block.data(), static_cast<std::streamsize>(block.size()));
    tail = block + tail;
    end = start;
    const auto stop = tail.find_last_not_of("\r\n \t");
    if (stop == std::string::npos) continue;
    const auto newline = tail.find_last_of('\n', stop);
    if (newline != std::string::npos || start == 0) {
      const auto begin = newline == std::string::npos ? 0 : newline + 1;
      return tail.substr(begin, stop - begin + 1);
    }
  }
  return {};
}

std::string utcNowIso() {
  const auto now = std::chrono::system_clock::now();
  const auto seconds = std::chrono::system_clock::to_time_t(now);
  const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(
                          now.time_since_epoch()).count() % 1000;
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &seconds);
#else
  gmtime_r(&seconds, &tm);
#endif
  char buffer[40];
  std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900,
                tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
                static_cast<int>(millis));
  return buffer;
}

std::string randomNonce() {
  std::random_device device;
  std::ostringstream out;
  for (int i = 0; i < 4; ++i) {
    char part[9];
    std::snprintf(part, sizeof(part), "%08x", static_cast<unsigned>(device()));
    out << part;
  }
  return out.str();
}

bool switchedOff(const char* value) {
  if (!value) return false;
  std::string text(value);
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text == "0" || text == "off" || text == "false" || text == "no";
}

}  // namespace

std::string findModelStore(const std::string& modelPath, int maxLevels) {
  if (modelPath.empty()) return {};
  fs::path dir = absoluteNormal(fs::path(modelPath)).parent_path();
  for (int level = 0; level < maxLevels && !dir.empty(); ++level) {
    if (isStoreDir(dir)) return dir.string();
    const auto parent = dir.parent_path();
    if (parent == dir) break;
    dir = parent;
  }
  return {};
}

ModelUsageResult recordModelUsage(const std::string& outputDir, const std::string& experimentPath,
                                  const char* envStore, const char* envSwitch) {
  ModelUsageResult result;
  if (switchedOff(envSwitch)) {
    result.skipped = "disabled by TRECH_MODEL_USAGE";
    return result;
  }
  try {
    const fs::path runDir = absoluteNormal(fs::path(outputDir.empty() ? "." : outputDir));
    const fs::path provenance = runDir / "trech_provenance.jsonl";
    const std::string line = lastLine(provenance);
    if (line.empty()) {
      result.skipped = "no provenance record";
      return result;
    }
    const auto record = nlohmann::json::parse(line);
    if (!record.is_object() || !record.contains("model_artifacts") ||
        !record["model_artifacts"].is_object() ||
        !record["model_artifacts"].contains("models") ||
        !record["model_artifacts"]["models"].is_array()) {
      result.skipped = "the last provenance record lists no model artifacts";
      return result;
    }
    if (record.contains("failure")) {
      result.skipped = "the run failed";
      return result;
    }
    nlohmann::json models = nlohmann::json::array();
    std::vector<std::string> stores;
    const auto addStore = [&](const std::string& store) {
      if (!store.empty() && std::find(stores.begin(), stores.end(), store) == stores.end())
        stores.push_back(store);
    };
    for (const auto& model : record["model_artifacts"]["models"]) {
      if (!model.is_object() || !model.value("loaded", false) || !model.contains("sha256") ||
          !model["sha256"].is_string())
        continue;
      const std::string declared = model.value("path", std::string());
      nlohmann::json used = {{"name", model.value("name", std::string())},
                             {"sha256", model["sha256"]},
                             {"path", declared}};
      // A TorchScript module counts only with the .io.json sidecar it was registered with.
      if (model.contains("io_sidecar_sha256")) used["io_sidecar_sha256"] = model["io_sidecar_sha256"];
      models.push_back(std::move(used));
      addStore(findModelStore(resolveArtifactPath(declared, experimentPath)));
    }
    result.models = static_cast<int>(models.size());
    if (models.empty()) {
      result.skipped = "no loaded model with a SHA-256";
      return result;
    }
    if (envStore && *envStore) {
      const fs::path store = absoluteNormal(fs::path(envStore));
      if (isStoreDir(store)) addStore(store.string());
    }
    if (stores.empty()) {
      result.skipped = "no loaded model lies in a trech-ml store";
      return result;
    }
    std::error_code ec;
    const auto bytes = fs::file_size(provenance, ec);
    const nlohmann::json usage = {
        {"schema", "trech_model_usage_v1"},
        {"run", runDir.string()},
        {"config_hash", record.value("config_hash", std::string())},
        {"provenance_bytes", ec ? nlohmann::json(nullptr) : nlohmann::json(bytes)},
        {"at", utcNowIso()},
        {"nonce", randomNonce()},
        {"models", models}};
    const std::string text = usage.dump() + "\n";
    for (const auto& store : stores) {
      // One append-mode write per line: concurrent runs never interleave inside a line.
      std::FILE* file = std::fopen((fs::path(store) / "usage.jsonl").string().c_str(), "ab");
      if (!file) continue;
      const bool ok = std::fwrite(text.data(), 1, text.size(), file) == text.size();
      std::fclose(file);
      if (ok) result.stores.push_back(store);
    }
    if (result.stores.empty()) result.skipped = "could not append to the store's usage journal";
  } catch (const std::exception& error) {
    result.skipped = std::string("usage not recorded: ") + error.what();
  }
  return result;
}

ModelUsageResult recordModelUsageFromEnvironment(const std::string& outputDir,
                                                 const std::string& experimentPath) {
  return recordModelUsage(outputDir, experimentPath, std::getenv("TRECH_MODEL_STORE"),
                          std::getenv("TRECH_MODEL_USAGE"));
}

}  // namespace trech
