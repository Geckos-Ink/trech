#pragma once
// Engine-side model-usage journal for the trech-ml checkpoint store.
//
// After a successful run, the engine reads the run_end provenance record it just wrote. For each
// model it actually loaded, it finds the trech-ml store holding the file and appends one line to
// that store's `usage.jsonl`. A store holds a file when one of the file's ancestor directories
// has an `index.json` with the `trech_model_registry_v1` schema; `TRECH_MODEL_STORE` is also
// checked. The store folds the journal into its registry the next time it is written (see
// tools/ml/lib/store.js `ingestUsage`), so runs started outside Studio count toward use counts,
// "used by runs" and the unused-days budget.
//
// The journal lives in the store, never in the run's output directory, so run outputs stay
// byte-reproducible. Recording is best effort: an I/O problem never fails a run. Set
// TRECH_MODEL_USAGE=0 (or off/false/no) to turn it off.
#include <string>
#include <vector>

namespace trech {

struct ModelUsageResult {
  std::vector<std::string> stores;  // store directories a usage line was appended to
  int models = 0;                   // loaded models with a SHA-256 in the provenance record
  std::string skipped;              // why nothing was recorded (empty when something was)
};

// The nearest ancestor directory of `modelPath` whose index.json is a trech_model_registry_v1
// index, or "" when the file is not inside a store. At most `maxLevels` parents are checked.
std::string findModelStore(const std::string& modelPath, int maxLevels = 16);

// Read the last record of <outputDir>/trech_provenance.jsonl and append one
// `trech_model_usage_v1` line to every store that holds a loaded model (plus `envStore` when it
// is a store). `experimentPath` resolves scenario-relative model paths, as the JS runtime does.
// `envSwitch` is the value of TRECH_MODEL_USAGE (nullptr when unset).
ModelUsageResult recordModelUsage(const std::string& outputDir, const std::string& experimentPath,
                                  const char* envStore, const char* envSwitch);

// recordModelUsage with TRECH_MODEL_STORE and TRECH_MODEL_USAGE read from the environment.
ModelUsageResult recordModelUsageFromEnvironment(const std::string& outputDir,
                                                 const std::string& experimentPath);

}  // namespace trech
