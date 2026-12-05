#include "TemporaryDirectory.hpp"

// Unit test for GenericSurrogate: the scenario-agnostic named-IO surrogate.
// Covers the general feed-forward JSON schema (with hidden layer + activation
// + output destandardisation), rejection of missing/non-finite inputs, and
// loading the two committed specialised schemas (ridge_optics_n_v1,
// logistic_stratifier_v1) generically.

#include "trech/ml/GenericSurrogate.hpp"
#include "trech/ml/ScaleCascade.hpp"
#include "trech/core/Provenance.hpp"
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

int failures = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++failures;
  }
}

bool approx(double a, double b, double tol = 1e-6) {
  return std::abs(a - b) <= tol;
}

std::string writeTemp(const std::string& contents, const std::string& name) {
  static const trech::test::TemporaryDirectory directory;
  const std::string path = (directory.path() / name).string();
  std::ofstream out(path);
  out << contents;
  out.close();
  return path;
}

}  // namespace

int main() {
  // Unit labels belong to the loaded snapshot. Missing is unknown; malformed
  // metadata invalidates the artifact rather than silently dropping the check.
  {
    auto model = nlohmann::json::parse(R"({"model":"generic_surrogate_v1",
      "input_features":["x"],"output_features":["y"],
      "layers":[{"weights":[[2]],"bias":[0]}]})");
    const auto units = nlohmann::json::parse(R"({"inputs":{"x":"K"},"outputs":{"y":"K/s"}})");
    model["feature_units"] = units;
    trech::ml::GenericSurrogate loaded;
    const auto path = writeTemp(model.dump(), "test_feature_units.json");
    expect(loaded.load(path) && loaded.inputUnits().at("x") == "K" && loaded.outputUnits().at("y") == "K/s",
           "complete artifact unit labels load");
    auto changed = model;
    changed["feature_units"]["inputs"]["x"] = "degC";
    writeTemp(changed.dump(), "test_feature_units.json");
    expect(loaded.inputUnits().at("x") == "K", "unit labels retain loaded snapshot after replacement");
    expect(loaded.load(path) && loaded.inputUnits().at("x") == "degC", "reload refreshes unit labels");
    const std::vector<nlohmann::json> invalid = {
      nullptr, nlohmann::json::array(), nlohmann::json::object(),
      {{"inputs", {{"x", "K"}}}},
      {{"inputs", {{"x", "K"}}}, {"outputs", {{"other", "K/s"}}}},
      {{"inputs", {{"x", "K"}, {"extra", "1"}}}, {"outputs", {{"y", "K/s"}}}},
      {{"inputs", {{"x", 1}}}, {"outputs", {{"y", "K/s"}}}},
      {{"inputs", {{"x", " \t"}}}, {"outputs", {{"y", "K/s"}}}},
      {{"inputs", {{"x", std::string("K\0s", 3)}}}, {"outputs", {{"y", "K/s"}}}}
    };
    for (const auto& bad : invalid) {
      model["feature_units"] = bad;
      writeTemp(model.dump(), "test_feature_units.json");
      expect(!loaded.load(path) && !loaded.loaded() && loaded.contentId().empty() &&
             loaded.inputUnits().empty() && loaded.outputUnits().empty(),
             "malformed unit declarations fail closed and clear snapshot");
      std::vector<double> prediction;
      expect(!loaded.predictVector({1}, &prediction), "invalid units cannot leave executable weights");
    }
    model.erase("feature_units");
    writeTemp(model.dump(), "test_feature_units.json");
    expect(loaded.load(path) && loaded.inputUnits().empty() && loaded.outputUnits().empty(),
           "legacy artifacts retain unknown unit labels");
    std::remove(path.c_str());
    expect(!loaded.load(path) && loaded.inputUnits().empty() && loaded.outputUnits().empty(),
           "missing reload clears unit labels");
  }
  // Identities belong to the loaded byte snapshot, not the current path or a
  // reserialized JSON object. A failed reload must never retain the old ID.
  {
    expect(trech::fnv1a64Hex("") == "cbf29ce484222325" &&
           trech::fnv1a64Hex("hello") == "a430d84680aabd0b" &&
           trech::fnv1a64Hex(std::string("a\0b", 3)) != trech::fnv1a64Hex("a"),
           "byte fingerprint uses stable FNV-1a-64 including embedded nulls");
    const std::string bytes = R"({"model":"generic_surrogate_v1","input_features":["x"],"output_features":["y"],"layers":[{"weights":[[2]],"bias":[0]}]})";
    const auto path = writeTemp(bytes, "test_content_identity.json");
    const auto clone = writeTemp(bytes, "test_content_clone.json");
    trech::ml::GenericSurrogate model, other;
    expect(model.contentId().empty() && model.contentSha256().empty() && model.contentSizeBytes() == 0,
           "unloaded model has no identity");
    expect(model.load(path) && other.load(clone), "identity fixtures load");
    const auto identity = model.contentId();
    const auto sha256 = model.contentSha256();
    expect(sha256 == trech::sha256Hex(bytes) && other.contentSha256() == sha256 &&
           model.contentSizeBytes() == bytes.size(), "SHA-256 and size describe exact loaded bytes");
    expect(identity == "fnv1a64:" + trech::fnv1a64Hex(bytes) && other.contentId() == identity,
           "identity hashes exact bytes independently of path");
    writeTemp(bytes + "\n", "test_content_identity.json");
    expect(model.contentId() == identity && model.contentSha256() == sha256 &&
           model.contentSizeBytes() == bytes.size(), "file replacement does not alter loaded identity");
    expect(other.load(path) && other.contentId() != identity && other.contentSha256() != sha256 &&
           other.contentSizeBytes() == bytes.size() + 1,
           "fresh load fingerprints changed bytes including whitespace");
    std::vector<double> y;
    expect(model.predictVector({3}, &y) && y[0] == 6, "loaded snapshot retains prediction");
    std::remove(path.c_str());
    expect(model.contentId() == identity && !model.load(path) && model.contentId().empty() &&
           model.contentSha256().empty() && model.contentSizeBytes() == 0 && !model.loaded(),
           "missing reload clears identity and loaded state");
    writeTemp(bytes + " trailing garbage", "test_content_identity.json");
    expect(!other.load(path) && other.contentId().empty() && other.contentSha256().empty() &&
           other.contentSizeBytes() == 0, "malformed artifact has no loaded identity");
    writeTemp("{}", "test_content_identity.json");
    expect(!other.load(path) && other.contentId().empty(), "invalid model has no loaded identity");
    std::remove(path.c_str());
    std::remove(clone.c_str());
  }
  // Encoded positive outputs are decoded AFTER destandardisation. Legacy
  // readers cannot mistake this log-space network for a physical-value model.
  {
    const std::string path = writeTemp(R"({
      "model":"generic_surrogate_v2", "input_features":["x"],
      "output_features":["temperature","drag"],
      "feature_units":{"inputs":{"x":"1"},"outputs":{"temperature":"K","drag":"N"}},
      "output_mean":[10,0], "output_std":[2,1],
      "output_transforms":["identity","exp"],
      "network":{"layers":[{"weights":[[3],[2]],"bias":[0,0],"activation":"none"}]}
    })", "test_generic_links.json");
    trech::ml::GenericSurrogate model;
    expect(model.load(path), "v2 log-output model loads");
    expect(model.modelId() == "generic_surrogate_v2", "v2 schema retained");
    expect(model.outputUnits().at("drag") == "N", "v2 unit labels describe decoded outputs");
    std::vector<double> y;
    expect(model.predictVector({1}, &y) && approx(y[0], 16) && approx(y[1], std::exp(2.0)),
           "mixed identity/exp outputs decode in natural units");
    trech::ml::GenericSurrogate::Workspace workspace;
    double input = 400, out[] = {91, 92};
    expect(!model.predictInto(&input, 1, out, 2, workspace) && out[0] == 91 && out[1] == 92,
           "overflowing decode publishes no partial output");
    const std::string legacy = writeTemp(R"({
      "model":"generic_surrogate_v1","input_features":["x"],"output_features":["y"],
      "layers":[{"weights":[[2]],"bias":[0],"activation":"none"}]
    })", "test_generic_links_legacy.json");
    expect(model.load(legacy) && model.predictVector({1}, &y) && y[0] == 2,
           "reloading legacy model clears output decoders");
    std::remove(path.c_str());
    std::remove(legacy.c_str());
    const std::string invalid = writeTemp(R"({
      "model":"generic_surrogate_v2","input_features":["x"],"output_features":["y"],
      "output_transforms":["guess"],
      "network":{"layers":[{"weights":[[1]],"bias":[0]}]}
    })", "test_generic_links_invalid.json");
    expect(!model.load(invalid), "unknown inverse link fails closed");
    std::remove(invalid.c_str());
    const char* malformed[] = {
      R"({"model":"generic_surrogate_v2","input_features":["x"],"output_features":["y"],"output_transforms":["exp"],"layers":[{"weights":[[1]],"bias":[0]}]})",
      R"({"model":"generic_surrogate_v2","input_features":["x"],"output_features":["y"],"network":{"layers":[{"weights":[[1]],"bias":[0]}]}})",
      R"({"model":"generic_surrogate_v2","input_features":["x"],"output_features":["y"],"output_transforms":[],"network":{"layers":[{"weights":[[1]],"bias":[0]}]}})",
      R"({"model":"generic_surrogate_v1","input_features":["x"],"output_features":["y"],"output_transforms":["exp"],"layers":[{"weights":[[1]],"bias":[0]}]})",
      R"({"model":"generic_surrogate_v99","input_features":["x"],"output_features":["y"],"layers":[{"weights":[[1]],"bias":[0]}]})"
    };
    for (const char* fixture : malformed) {
      const auto bad = writeTemp(fixture, "test_generic_links_malformed.json");
      expect(!model.load(bad), "malformed/version-incompatible encoded model fails closed");
      std::remove(bad.c_str());
    }
  }

  // Basis output head: the network sees only its network inputs and emits
  // coefficient channels; each output is coefficients times raw term values (+ bias).
  // Terms are exactly linear at any value, so coverage ignores them.
  {
    // c = network(s): channel 0 (term u) = 2*z_s, channel 1 (term v) = -1 + 0*z_s,
    // channel 2 (bias) = 0.5; z_s = (s - 1) / 2, channel scalers mean [1, 0, 0], std [1, 3, 1].
    const auto path = writeTemp(R"({
      "model":"generic_surrogate_v2","input_features":["u","s","v"],
      "output_features":["y"],"input_mean":[0,1,0],"input_std":[1,2,1],
      "output_transforms":["identity"],
      "network":{"layers":[{"weights":[[2],[-0.3333333333333333],[0]],"bias":[0,0,0.5],"activation":"none"}],
        "basis":{"network_inputs":["s"],"outputs":[{"terms":["u","v"],"bias":true}],
                 "channel_mean":[1,0,0],"channel_std":[1,3,1]}},
      "input_domain":{"standardized_radius":[1,1,1]}
    })", "test_generic_basis.json");
    trech::ml::GenericSurrogate model;
    expect(model.load(path), "basis-head model loads");
    std::vector<double> y;
    // s=3 -> z=1: coefficient for u = 2*1*1+1 = 3, for v = -1/3*3 = -1, bias 0.5.
    expect(model.predictVector({10, 3, 4}, &y) && approx(y[0], 3 * 10 - 1 * 4 + 0.5, 1e-12),
           "basis output is coefficients times raw terms plus bias");
    expect(model.predictVector({1e6, 3, 0}, &y) && approx(y[0], 3e6 + 0.5, 1e-6),
           "basis output stays linear far outside any term range");
    {
      // The coefficient memo is exact: one workspace across changing and repeating
      // network inputs gives the same doubles as a fresh workspace per call.
      trech::ml::GenericSurrogate::Workspace shared;
      const double rows[][3] = {{10, 3, 4}, {7, 3, -2}, {1, 5, 2}, {10, 3, 4}, {-0.0, 0.0, 1}, {0, -0.0, 1}};
      bool same = true;
      for (const auto& row : rows) {
        trech::ml::GenericSurrogate::Workspace fresh;
        double a = 0, b = 0;
        same = same && model.predictInto(row, 3, &a, 1, shared) &&
               model.predictInto(row, 3, &b, 1, fresh) && a == b;
      }
      expect(same, "basis coefficient memo returns the recomputed doubles");
      // Reloading a different model into the same object invalidates the memo.
      double before = 0, after = 0;
      const double row[3] = {10, 3, 4};
      model.predictInto(row, 3, &before, 1, shared);
      const auto other = writeTemp(R"({
        "model":"generic_surrogate_v2","input_features":["u","s","v"],"output_features":["y"],
        "input_mean":[0,1,0],"input_std":[1,2,1],"output_transforms":["identity"],
        "network":{"layers":[{"weights":[[0],[0],[0]],"bias":[1,1,1],"activation":"none"}],
          "basis":{"network_inputs":["s"],"outputs":[{"terms":["u","v"],"bias":true}],
                   "channel_mean":[0,0,0],"channel_std":[1,1,1]}}
      })", "test_generic_basis_other.json");
      expect(model.load(other) && model.predictInto(row, 3, &after, 1, shared) && after == 15.0 &&
                 before != after,
             "reloaded basis model does not reuse the previous model's coefficients");
      std::remove(other.c_str());
      expect(model.load(path), "basis-head model reloads");
    }
    const auto cov = model.coverageVector({1e6, 2, -1e6});
    expect(cov.inDomain && cov.outOfDomainInputs.empty(), "basis terms are not coverage coordinates");
    const auto off = model.coverageVector({0, 7, 0});
    expect(!off.inDomain && off.outOfDomainInputs.size() == 1 && off.outOfDomainInputs[0] == "s",
           "network inputs keep their coverage check");
    std::remove(path.c_str());
    const char* malformed[] = {
      // a term fed to the network too
      R"({"model":"generic_surrogate_v2","input_features":["u","s"],"output_features":["y"],"output_transforms":["identity"],"network":{"layers":[{"weights":[[1]],"bias":[0]}],"basis":{"network_inputs":["s"],"outputs":[{"terms":["s"]}],"channel_mean":[0],"channel_std":[1]}}})",
      // an input that is neither
      R"({"model":"generic_surrogate_v2","input_features":["u","s","w"],"output_features":["y"],"output_transforms":["identity"],"network":{"layers":[{"weights":[[1]],"bias":[0]}],"basis":{"network_inputs":["s"],"outputs":[{"terms":["u"]}],"channel_mean":[0],"channel_std":[1]}}})",
      // a non-identity link
      R"({"model":"generic_surrogate_v2","input_features":["u","s"],"output_features":["y"],"output_transforms":["exp"],"network":{"layers":[{"weights":[[1]],"bias":[0]}],"basis":{"network_inputs":["s"],"outputs":[{"terms":["u"]}],"channel_mean":[0],"channel_std":[1]}}})",
      // a non-trivial output scaler that the head would ignore
      R"({"model":"generic_surrogate_v2","input_features":["u","s"],"output_features":["y"],"output_std":[2],"output_transforms":["identity"],"network":{"layers":[{"weights":[[1]],"bias":[0]}],"basis":{"network_inputs":["s"],"outputs":[{"terms":["u"]}],"channel_mean":[0],"channel_std":[1]}}})",
      // last layer width != channel count
      R"({"model":"generic_surrogate_v2","input_features":["u","s"],"output_features":["y"],"output_transforms":["identity"],"network":{"layers":[{"weights":[[1],[1]],"bias":[0,0]}],"basis":{"network_inputs":["s"],"outputs":[{"terms":["u"]}],"channel_mean":[0],"channel_std":[1]}}})"
    };
    for (const char* fixture : malformed) {
      const auto bad = writeTemp(fixture, "test_generic_basis_malformed.json");
      expect(!model.load(bad), "malformed basis head fails closed");
      std::remove(bad.c_str());
    }
  }

  // Fraction outputs decode from logits after scaling. A finite extreme logit
  // may saturate; a non-finite network/scaler value must fail atomically.
  {
    const auto path = writeTemp(R"({
      "model":"generic_surrogate_v2","input_features":["x"],
      "output_features":["raw","positive","fraction"],
      "output_mean":[10,0,-1],"output_std":[2,1,2],
      "output_transforms":["identity","exp","sigmoid"],
      "network":{"layers":[{"weights":[[1],[0],[1]],"bias":[0,0,0]}]}
    })", "test_generic_probability_links.json");
    trech::ml::GenericSurrogate model;
    expect(model.load(path), "mixed fraction/positive/identity model loads");
    std::vector<double> y;
    expect(model.predictVector({1}, &y) && y[0] == 12 && y[1] == 1 &&
               approx(y[2], 1.0 / (1.0 + std::exp(-1.0))),
           "fraction link follows output scaling and mixes with other links");
    trech::ml::GenericSurrogate::Workspace workspace;
    for (double x : {-1000.0, 0.0, 1000.0}) {
      double out[] = {-1, -1, -1};
      expect(model.predictInto(&x, 1, out, 3, workspace) &&
                 std::isfinite(out[2]) && out[2] >= 0 && out[2] <= 1,
             "finite extreme logits remain bounded without exponential overflow");
      expect(model.predictVector({x}, &y) && y[2] == out[2],
             "fraction links match between positional APIs with reused scratch");
      std::unordered_map<std::string, double> named;
      expect(model.predict({{"x", x}}, &named) && named.at("fraction") == out[2],
             "named fraction prediction agrees with operator path");
    }
    double huge = std::numeric_limits<double>::max(), out[] = {91, 92, 93};
    expect(!model.predictInto(&huge, 1, out, 3, workspace) &&
               out[0] == 91 && out[1] == 92 && out[2] == 93,
           "overflowing encoded fraction or identity publishes no partial outputs");
    const auto overflow = writeTemp(R"({
      "model":"generic_surrogate_v2","input_features":["x"],"output_features":["p"],
      "output_std":[2],"output_transforms":["sigmoid"],
      "network":{"layers":[{"weights":[[1]],"bias":[0]}]}
    })", "test_generic_probability_overflow.json");
    expect(model.load(overflow), "fraction-only overflow fixture loads");
    double sentinel = 71;
    expect(!model.predictInto(&huge, 1, &sentinel, 1, workspace) && sentinel == 71,
           "sigmoid cannot hide a non-finite encoded value as a valid probability");
    const auto legacy = writeTemp(R"({
      "model":"generic_surrogate_v1","input_features":["x"],"output_features":["p"],
      "layers":[{"weights":[[1]],"bias":[0]}]
    })", "test_generic_probability_reload.json");
    expect(model.load(legacy) && model.predictVector({2}, &y) && y[0] == 2,
           "legacy reload clears sigmoid decoding");
    std::remove(path.c_str());
    std::remove(overflow.c_str());
    std::remove(legacy.c_str());
  }

  // 1) General linear model, two inputs -> one output, with input
  //    standardisation and output destandardisation.
  //    Standardised: xs = [(a-1)/2, (b-0)/1]; raw = 2*xs0 + 3*xs1 + 0.5;
  //    out = raw*10 + 100.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["a", "b"],
      "output_features": ["y"],
      "input_mean": [1.0, 0.0],
      "input_std": [2.0, 1.0],
      "output_mean": [100.0],
      "output_std": [10.0],
      "layers": [
        {"weights": [[2.0, 3.0]], "bias": [0.5], "activation": "none"}
      ]
    })";
    const std::string path = writeTemp(json, "test_generic_linear.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "general linear model should load");
    expect(m.loaded(), "loaded() true after general load");
    expect(m.inputNames().size() == 2 && m.outputNames().size() == 1,
           "general model input/output names sized right");

    // a=3,b=2: xs=[(3-1)/2,(2-0)/1]=[1,2]; raw=2*1+3*2+0.5=8.5; out=8.5*10+100
    std::unordered_map<std::string, double> in{{"a", 3.0}, {"b", 2.0},
                                               {"ignored", 9.0}};
    std::unordered_map<std::string, double> out;
    expect(m.predict(in, &out), "general predict should succeed");
    expect(out.count("y") == 1, "general predict emits named output y");
    expect(approx(out["y"], 185.0), "general linear predict == 185.0");

    // Missing molecular/context facts must never become synthetic zeros.
    std::unordered_map<std::string, double> inMissing{{"a", 3.0}};
    std::unordered_map<std::string, double> outMissing{{"sentinel", 9}};
    expect(!m.predict(inMissing, &outMissing) && outMissing.at("sentinel") == 9,
           "missing named input rejects without publishing outputs");
    expect(m.predict({{"a", 3}, {"b", 0}}, &outMissing) && approx(outMissing["y"], 125),
           "explicit zero remains a valid fact");
    trech::ml::GenericSurrogate::Workspace workspace;
    double nonfinite[] = {std::numeric_limits<double>::quiet_NaN(), 0};
    double destination = 19;
    expect(!m.predictInto(nonfinite, 2, &destination, 1, workspace) && destination == 19,
           "non-finite input does not publish a prediction");
    std::remove(path.c_str());
  }

  {
    const auto path = writeTemp(R"({
      "model":"generic_surrogate_v1", "input_features":["x"],
      "output_features":["safe","overflow"],
      "layers":[{"weights":[[1],[1e308]],"bias":[0,0]}]
    })", "test_generic_identity_overflow.json");
    trech::ml::GenericSurrogate model;
    expect(model.load(path), "identity overflow fixture loads");
    trech::ml::GenericSurrogate::Workspace workspace;
    double input = 10, out[] = {91, 92};
    expect(!model.predictInto(&input, 1, out, 2, workspace) && out[0] == 91 && out[1] == 92,
           "identity overflow rejects all outputs atomically");
    std::remove(path.c_str());
  }

  // 2) Two-layer model with sigmoid output in [0,1].
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["p"],
      "layers": [
        {"weights": [[1.0],[1.0]], "bias": [0.0, 0.0], "activation": "relu"},
        {"weights": [[1.0, 1.0]], "bias": [0.0], "activation": "sigmoid"}
      ]
    })";
    const std::string path = writeTemp(json, "test_generic_mlp.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "two-layer model should load");
    std::unordered_map<std::string, double> out;
    expect(m.predict({{"x", 0.0}}, &out), "mlp predict x=0 ok");
    expect(approx(out["p"], 0.5), "sigmoid(0) == 0.5");
    expect(m.predict({{"x", 10.0}}, &out), "mlp predict x=10 ok");
    // relu(10)=10 twice, sum=20, sigmoid(20) ~ 1.
    expect(out["p"] > 0.999 && out["p"] <= 1.0, "sigmoid(20) ~ 1");
    std::remove(path.c_str());
  }

  // 3) Bad model: final layer width != output_features must fail to load.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["a", "b"],
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_bad.json");
    trech::ml::GenericSurrogate m;
    expect(!m.load(path), "mismatched output width should fail to load");
    expect(!m.loaded(), "loaded() false after failed load");
    std::remove(path.c_str());
  }

  // 4) Committed ridge_optics_n_v1 schema loads generically -> refractive_index.
  {
    const char* candidates[] = {
        "data/optics_surrogate_ridge.json",
        "../../data/optics_surrogate_ridge.json",
        "../../../data/optics_surrogate_ridge.json",
        "../../../../data/optics_surrogate_ridge.json",
    };
    std::string path;
    for (const char* c : candidates) {
      std::ifstream f(c);
      if (f.good()) {
        path = c;
        break;
      }
    }
    if (!path.empty()) {
      trech::ml::GenericSurrogate m;
      expect(m.load(path), "committed ridge model should load generically");
      expect(m.modelId() == "ridge_optics_n_v1", "ridge modelId preserved");
      expect(m.outputNames().size() == 1 &&
                 m.outputNames()[0] == "refractive_index",
             "ridge output named refractive_index");
      // Water: H 0.1119, O 0.8881, density 1.0 -> n around 1.3.
      std::unordered_map<std::string, double> out;
      std::unordered_map<std::string, double> water;
      for (const auto& name : m.inputNames()) water[name] = 0.0;
      water["H"] = 0.1119;
      water["O"] = 0.8881;
      water["density_gcm3"] = 1.0;
      expect(m.predict(water, &out),
             "ridge generic predict for water ok");
      expect(out["refractive_index"] > 1.1 && out["refractive_index"] < 1.6,
             "ridge water n in a physical band");
    } else {
      std::fprintf(stderr,
                   "note: skipping committed-ridge check (not found at %s)\n",
                   path.c_str());
    }
  }

  // 5) Coverage with a HEURISTIC domain (model carries no input_domain block):
  //    an input beyond kDefaultStandardizedDomainRadius (3 sigma) is flagged
  //    out-of-domain, domainMeasured is false.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["y"],
      "input_mean": [0.0],
      "input_std": [1.0],
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_cov_heur.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "heuristic-domain model should load");
    expect(!m.domainMeasured(), "no input_domain block -> domain not measured");

    const auto in = m.coverage({{"x", 1.0}});  // z=1 < 3 -> in
    expect(in.inDomain, "x=1 (z=1) is in the heuristic domain");
    expect(!in.domainMeasured, "coverage reports heuristic (not measured)");
    expect(approx(in.maxStandardizedDeviation, 1.0), "max |z| == 1");
    expect(approx(in.extrapolation, 0.0), "no extrapolation in-domain");
    expect(in.outOfDomainInputs.empty(), "no out-of-domain inputs");

    const auto out = m.coverage({{"x", 5.0}});  // z=5 > 3 -> out by 2
    expect(!out.inDomain, "x=5 (z=5) is out of the heuristic domain");
    expect(approx(out.extrapolation, 2.0), "extrapolation == |z|-radius == 2");
    expect(out.outOfDomainInputs.size() == 1 &&
               out.outOfDomainInputs[0] == "x",
           "input x recorded out-of-domain");
    std::remove(path.c_str());
  }

  // 6) Coverage with a MEASURED domain (input_domain.standardized_radius): the
  //    per-feature trained hull edge overrides the heuristic; domainMeasured
  //    is true, and the tighter radius flags a point the heuristic would pass.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["y"],
      "input_mean": [0.0],
      "input_std": [1.0],
      "input_domain": {"standardized_radius": [2.0]},
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_cov_meas.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "measured-domain model should load");
    expect(m.domainMeasured(), "input_domain block -> domain measured");

    const auto in = m.coverage({{"x", 1.5}});  // z=1.5 < 2 -> in
    expect(in.inDomain && in.domainMeasured,
           "x=1.5 in the measured hull, reported measured");
    const auto out = m.coverage({{"x", 2.5}});  // z=2.5 > 2 -> out by 0.5
    expect(!out.inDomain, "x=2.5 outside the measured hull (heuristic 3 would pass)");
    expect(approx(out.extrapolation, 0.5), "measured extrapolation == 0.5");
    std::remove(path.c_str());
  }

  // 7) A MISSING input the model needs (far from its training mean) is honestly
  //    flagged: it defaults to 0, and 0 is out of that feature's domain.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["a", "b"],
      "output_features": ["y"],
      "input_mean": [0.0, 10.0],
      "input_std": [1.0, 1.0],
      "layers": [{"weights": [[1.0, 1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_cov_missing.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "missing-input coverage model should load");
    // b omitted -> 0; z_b = (0-10)/1 = -10 -> |z|=10 > 3.
    const auto cov = m.coverage({{"a", 0.5}});
    expect(!cov.inDomain, "a missing input far from its mean is out-of-domain");
    expect(cov.outOfDomainInputs.size() == 1 &&
               cov.outOfDomainInputs[0] == "b",
           "the missing input 'b' is the out-of-domain one");
    expect(approx(cov.extrapolation, 7.0), "extrapolation == 10 - 3 == 7");
    std::remove(path.c_str());
  }

  // 8) Carried training provenance + held-out accuracy (workstream 3 b + c):
  //    a model can carry the dimension-scale band(s) it was trained on and its
  //    held-out R2 so the cascade can flag off-band use and grade the gap.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["y"],
      "trained_scale_bands": ["meso"],
      "holdout": {"r2_min": 0.87, "n": 12},
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_prov.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "provenance-carrying model should load");
    expect(m.trainedScaleBands().size() == 1 &&
               m.trainedScaleBands()[0] == "meso",
           "trained_scale_bands loaded (meso)");
    expect(m.hasHoldout(), "hasHoldout true when holdout block present");
    expect(approx(m.holdoutR2Min(), 0.87), "holdoutR2Min == 0.87");
    expect(m.holdoutSamples() == 12, "holdoutSamples == 12");
    std::remove(path.c_str());
  }

  // 9) A model without those blocks reports them absent (never a fake 0 == R2):
  //    illustrative hand-authored maps carry no provenance/metrics.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["y"],
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_noprov.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "no-provenance model should load");
    expect(m.trainedScaleBands().empty(),
           "trained_scale_bands empty when absent (unknown)");
    expect(!m.hasHoldout(), "hasHoldout false when no holdout block");
    std::remove(path.c_str());
  }

  // 10) Starved-region signal (density INSIDE the hull): a value within the
  //     trained range but in an empty occupancy bin is flagged starved, while
  //     staying in-domain (distinct from the beyond-the-edge extrapolation flag).
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["y"],
      "input_mean": [5.0], "input_std": [3.0],
      "input_domain": {
        "standardized_radius": [2.0],
        "input_min": [0.0], "input_max": [10.0],
        "occupancy": {"bins": 4, "counts": [[5, 0, 0, 3]]}
      },
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_starved.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "occupancy model should load");
    expect(m.hasOccupancy(), "hasOccupancy true with an occupancy block");

    const auto dense = m.coverage({{"x", 1.0}});  // bin 0, count 5 -> populated
    expect(dense.inDomain && dense.starvedInputs.empty(),
           "x=1 sits in a populated bin (not starved)");
    const auto hole = m.coverage({{"x", 3.0}});   // bin 1, count 0 -> empty
    expect(hole.inDomain, "x=3 is in-domain (|z|<radius), not an edge extrapolation");
    expect(hole.starvedInputs.size() == 1 && hole.starvedInputs[0] == "x",
           "x=3 in an empty in-range bin is flagged starved");
    const auto dense2 = m.coverage({{"x", 8.0}});  // bin 3, count 3 -> populated
    expect(dense2.starvedInputs.empty(), "x=8 sits in a populated bin");
    std::remove(path.c_str());
  }

  // 10b) JOINT starved region: the hole the per-feature checks cannot see.
  //      Training covered (cold, slow) and (hot, fast) only. The point
  //      (cold, fast) is inside BOTH features' ranges and inside every occupancy
  //      bin that matters, yet no training point sits anywhere near it.
  {
    // Two clusters in standardized space: around (-1,-1) and (+1,+1).
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["temperature", "rate"],
      "output_features": ["y"],
      "input_mean": [10.0, -20.0],
      "input_std": [2.0, 4.0],
      "input_domain": {
        "standardized_radius": [1.5, 1.5],
        "joint": {
          "metric": "euclidean_standardized",
          "centers": [[-1.0, -1.0], [1.0, 1.0]],
          "radius": 0.5,
          "quantile": 0.99
        }
      },
      "layers": [{"weights": [[1.0, 1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_joint.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "joint-domain model should load");
    expect(m.hasJointDomain(), "hasJointDomain true with a joint block");

    // On a training cluster: covered.
    const auto near = m.coverage({{"temperature", 8.0}, {"rate", -24.0}});
    expect(near.jointMeasured, "coverage reports the joint check was performed");
    expect(!near.jointStarved, "a point on a training cluster is not joint-starved");
    expect(approx(near.jointDistance, 0.0), "distance to its own center is 0");

    // The hole BETWEEN the clusters: every per-feature check passes.
    const auto hole = m.coverage({{"temperature", 8.0}, {"rate", -16.0}});
    expect(hole.inDomain,
           "the off-diagonal point passes every per-feature domain check");
    expect(hole.outOfDomainInputs.empty(),
           "no single input is out of range at the joint hole");
    expect(hole.starvedInputs.empty(),
           "per-feature occupancy cannot see the joint hole either");
    expect(hole.jointStarved,
           "the joint check flags a point far from every training cluster");
    expect(approx(hole.jointDistance, 2.0),
           "joint distance is the standardized distance to the nearest cluster");
    expect(approx(hole.jointRadius, 0.5), "the trained covering radius is reported");

    // Just inside the covering radius stays clean (no false alarm next to data).
    const auto close = m.coverage({{"temperature", 8.0}, {"rate", -22.4}});
    expect(!close.jointStarved, "a point within the covering radius is not starved");

    // Operators interleave prediction and coverage on the same scratch. Neither
    // a prior activation nor a prior coverage point may leak into the next call.
    trech::ml::GenericSurrogate::Workspace workspace;
    const std::vector<std::vector<double>> points{
        {8.0, -24.0}, {8.0, -16.0}, {12.0, -16.0}, {10.0, -20.0}};
    const double distances[] = {0.0, 2.0, 0.0, std::sqrt(2.0)};
    const double predictions[] = {-2.0, 0.0, 2.0, 0.0};
    for (std::size_t i = 0; i < points.size(); ++i) {
      double y = 0.0;
      expect(m.predictInto(points[i].data(), 2, &y, 1, workspace) &&
                 y == predictions[i],
             "prediction remains exact after reusing coverage scratch");
      const auto cov = m.coverageVector(points[i], workspace);
      expect(cov.inDomain && cov.jointMeasured &&
                 cov.jointStarved == (distances[i] > 0.5) &&
                 cov.jointDistance == distances[i],
             "joint coverage uses current standardized inputs with reused scratch");
    }
    std::remove(path.c_str());
  }

  // 10c) A model with no joint reference reports the check as NOT PERFORMED —
  //      unknown must never read as "checked and fine".
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["y"],
      "input_domain": {"standardized_radius": [2.0]},
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_nojoint.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "no-joint model should load");
    expect(!m.hasJointDomain(), "hasJointDomain false with no joint block");
    const auto cov = m.coverage({{"x", 0.5}});
    expect(!cov.jointMeasured, "joint check reported as not performed");
    expect(!cov.jointStarved && approx(cov.jointDistance, 0.0),
           "the unperformed joint check reports neutral values");
    std::remove(path.c_str());
  }

  // 10d) A malformed joint block (a center of the wrong width) is ignored
  //      entirely rather than half-applied.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["a", "b"],
      "output_features": ["y"],
      "input_domain": {
        "standardized_radius": [2.0, 2.0],
        "joint": {"centers": [[0.0, 0.0], [1.0]], "radius": 0.5}
      },
      "layers": [{"weights": [[1.0, 1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_badjoint.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "model with a malformed joint block still loads");
    expect(!m.hasJointDomain(), "a malformed joint reference is ignored, not partial");
    expect(!m.coverage({{"a", 9.0}, {"b", 9.0}}).jointMeasured,
           "no joint verdict is reported from a malformed reference");
    std::remove(path.c_str());
  }

  // 11b) Per-OUTPUT held-out accuracy: each metric block is read independently,
  //      so a model carrying r2+mae but no rmse reports exactly that, and an
  //      output missing from a block is reported absent rather than as 0.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["a", "b"],
      "holdout": {
        "r2_min": 0.5, "n": 400,
        "r2": {"a": 0.99, "b": 0.5},
        "mae": {"a": 0.01},
        "rmse": {"b": 3.5}
      },
      "layers": [{"weights": [[1.0],[1.0]], "bias": [0.0, 0.0],
                  "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_outacc.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "per-output accuracy model should load");
    expect(m.hasOutputAccuracy(), "hasOutputAccuracy true with a per-output block");

    const auto a = m.outputAccuracy(0);
    expect(a.hasR2 && approx(a.r2, 0.99), "output a carries its own R2");
    expect(a.hasMeanAbsoluteError && approx(a.meanAbsoluteError, 0.01),
           "output a carries its MAE");
    expect(!a.hasRootMeanSquaredError,
           "output a has no rmse entry -> absent, not 0");
    const auto b = m.outputAccuracy(1);
    expect(b.hasRootMeanSquaredError && approx(b.rootMeanSquaredError, 3.5),
           "output b carries its measured 1-sigma residual");
    expect(!b.hasMeanAbsoluteError, "output b has no mae entry -> absent");
    expect(!m.outputAccuracy(9).measured(),
           "an out-of-range output index reports nothing measured");
    // The model-wide summary is unchanged by the per-output split.
    expect(m.hasHoldout() && approx(m.holdoutR2Min(), 0.5),
           "model-wide r2_min stays the worst output");
    std::remove(path.c_str());
  }

  // 11b') Calibrated prediction interval: read independently of `holdout`,
  //       only with a nominal coverage in (0,1); invalid widths are skipped per
  //       output, and a block with no coverage claim yields no interval.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["a", "b", "c"],
      "prediction_interval": {
        "method": "split_conformal_cv_abs_residual",
        "nominal_coverage": 0.9,
        "half_width": {"a": 0.25, "b": -1.0}
      },
      "layers": [{"weights": [[1.0],[1.0],[1.0]], "bias": [0.0, 0.0, 0.0],
                  "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_interval.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "interval-only model should load");
    expect(!m.hasHoldout(), "an interval block is not a holdout block");
    expect(m.hasOutputAccuracy(), "an interval alone makes output accuracy present");
    const auto a = m.outputAccuracy(0);
    expect(a.hasIntervalHalfWidth && approx(a.intervalHalfWidth, 0.25) &&
               approx(a.intervalCoverage, 0.9),
           "output a carries its calibrated half-width and nominal coverage");
    expect(a.measured() && !a.hasRootMeanSquaredError,
           "interval counts as measured without inventing an rmse");
    expect(!m.outputAccuracy(1).hasIntervalHalfWidth,
           "a negative half-width is skipped, not clamped");
    expect(!m.outputAccuracy(2).measured(), "an output without a width stays absent");
    const auto records = trech::ml::collectOutputAccuracy(m);
    expect(records.size() == 1 && records[0].name == "a" &&
               records[0].hasIntervalHalfWidth &&
               approx(records[0].intervalHalfWidth, 0.25),
           "the cascade/predict accuracy record carries the interval");
    std::remove(path.c_str());

    const std::string bad = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"], "output_features": ["a"],
      "prediction_interval": {"nominal_coverage": 1.0, "half_width": {"a": 0.25}},
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string badPath = writeTemp(bad, "test_generic_interval_bad.json");
    trech::ml::GenericSurrogate b;
    expect(b.load(badPath), "model with an invalid interval block still loads");
    expect(!b.hasOutputAccuracy(), "coverage outside (0,1) yields no interval claim");
    std::remove(badPath.c_str());
  }

  // 11b'') Normalized interval: quantile * (offset + |prediction|) per output,
  //        read beside the marginal width; the cascade evaluates it at the
  //        value its stage predicted. Invalid entries and unknown scales are
  //        skipped without touching the marginal width.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["a", "b", "c"],
      "prediction_interval": {
        "nominal_coverage": 0.9,
        "half_width": {"a": 0.25, "b": 0.5},
        "normalized": {"scale": "offset_plus_abs_prediction",
                       "offset": {"a": 0.1, "b": 0.0, "c": 0.2},
                       "quantile": {"a": 2.0, "b": 1.0, "c": 3.0}}
      },
      "layers": [{"weights": [[1.0],[2.0],[-1.0]], "bias": [0.0, 0.0, 0.0],
                  "activation": "none"}]
    })";
    const std::string path = writeTemp(json, "test_generic_interval_norm.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "normalized-interval model should load");
    const auto a = m.outputAccuracy(0), b = m.outputAccuracy(1), c = m.outputAccuracy(2);
    expect(a.hasIntervalHalfWidth && a.hasNormalizedInterval && approx(a.intervalScaleOffset, 0.1) &&
               approx(a.intervalScaleQuantile, 2.0) && approx(a.normalizedHalfWidthAt(-0.4), 1.0),
           "output a: marginal width and normalized scale, 2 * (0.1 + |-0.4|) = 1.0");
    expect(b.hasIntervalHalfWidth && !b.hasNormalizedInterval,
           "a zero offset is skipped and keeps the marginal width");
    expect(!c.hasIntervalHalfWidth && c.hasNormalizedInterval && c.measured() &&
               approx(c.intervalCoverage, 0.9),
           "a normalized interval alone counts as measured, with its coverage");
    trech::ml::ScaleCascade cascade;
    cascade.addStage("spectrum", trech::ml::DimensionScale::kAtomic, &m);
    const auto run = cascade.run({{"x", 0.5}});
    expect(run.stages.size() == 1 && run.stages[0].ran, "the cascade stage runs");
    const auto& records = run.stages[0].outputAccuracy;
    expect(records.size() == 3 && records[0].name == "a" && records[0].hasPredictionHalfWidth &&
               approx(records[0].predictionHalfWidth, 2.0 * (0.1 + 0.5)) &&
               !records[1].hasPredictionHalfWidth && records[2].hasPredictionHalfWidth &&
               approx(records[2].predictionHalfWidth, 3.0 * (0.2 + 0.5)),
           "the stage evaluates each normalized width at its own prediction (c predicted -0.5)");
    std::remove(path.c_str());

    const std::string unknown = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"], "output_features": ["a"],
      "prediction_interval": {"nominal_coverage": 0.9, "half_width": {"a": 0.25},
        "normalized": {"scale": "log", "offset": {"a": 0.1}, "quantile": {"a": 2.0}}},
      "layers": [{"weights": [[1.0]], "bias": [0.0], "activation": "none"}]
    })";
    const std::string unknownPath = writeTemp(unknown, "test_generic_interval_scale.json");
    trech::ml::GenericSurrogate u;
    expect(u.load(unknownPath) && u.outputAccuracy(0).hasIntervalHalfWidth &&
               !u.outputAccuracy(0).hasNormalizedInterval,
           "an unknown normalized scale is ignored; the marginal width stays");
    std::remove(unknownPath.c_str());
  }

  // 11c) A committed trained operator really carries the metrics (this is the
  //      data the engine hands back as a measured uncertainty, so a regression
  //      that silently drops it must fail here, not in a scenario).
  {
    const char* candidates[] = {
        "data/polyurethane_cascade/meso_reaction_operator.json",
        "../../data/polyurethane_cascade/meso_reaction_operator.json",
        "../../../data/polyurethane_cascade/meso_reaction_operator.json",
        "../../../../data/polyurethane_cascade/meso_reaction_operator.json",
    };
    std::string path;
    for (const char* c : candidates) {
      std::ifstream f(c);
      if (f.good()) { path = c; break; }
    }
    if (!path.empty()) {
      trech::ml::GenericSurrogate m;
      expect(m.load(path), "committed meso operator should load");
      expect(m.hasOutputAccuracy(),
             "committed trained operator carries per-output held-out metrics");
      bool everyOutputMeasured = true;
      bool everyOutputHasSigma = true;
      for (std::size_t o = 0; o < m.outputNames().size(); ++o) {
        const auto acc = m.outputAccuracy(o);
        if (!acc.measured()) everyOutputMeasured = false;
        if (!acc.hasRootMeanSquaredError) everyOutputHasSigma = false;
      }
      expect(everyOutputMeasured, "every trained output carries a metric");
      expect(everyOutputHasSigma,
             "every trained output carries a measured 1-sigma residual (rmse)");
    } else {
      std::fprintf(stderr,
                   "note: skipping committed-operator accuracy check "
                   "(model not found)\n");
    }
  }

  // 11) The batched inference path (predictInto + a REUSED workspace) must
  //     agree BIT-FOR-BIT with the convenience predictVector form, and a reused
  //     workspace must carry no state between calls -- an operator evaluating
  //     thousands of elements per step relies on both, and a drift here would
  //     silently change physics that the determinism contract calls reproducible.
  {
    const std::string json = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["a", "b", "c"],
      "output_features": ["y0", "y1"],
      "input_mean": [0.5, -1.0, 2.0],
      "input_std": [1.5, 0.25, 3.0],
      "output_mean": [10.0, -4.0],
      "output_std": [2.5, 0.5],
      "layers": [
        {"weights": [[0.3, -0.7, 1.1], [2.0, 0.5, -0.25], [-1.3, 0.9, 0.4],
                     [0.6, -0.2, 0.8]],
         "bias": [0.1, -0.4, 0.7, 0.2], "activation": "tanh"},
        {"weights": [[0.9, -0.5, 0.25, 1.4], [-0.75, 1.1, 0.6, -0.3]],
         "bias": [0.05, -0.15], "activation": "none"}
      ]
    })";
    const std::string path = writeTemp(json, "test_generic_batched.json");
    trech::ml::GenericSurrogate m;
    expect(m.load(path), "batched-path model should load");

    trech::ml::GenericSurrogate::Workspace shared;
    bool identical = true;
    bool sized = true;
    for (int step = 0; step < 64; ++step) {
      const double t = 0.125 * static_cast<double>(step) - 4.0;
      const std::vector<double> x{t, 0.5 * t - 1.0, 2.0 - 0.25 * t};

      std::vector<double> viaVector;
      std::vector<double> viaWorkspace(m.outputNames().size(), 0.0);
      trech::ml::GenericSurrogate::Workspace fresh;
      std::vector<double> viaFresh(m.outputNames().size(), 0.0);
      if (!m.predictVector(x, &viaVector) ||
          !m.predictInto(x.data(), x.size(), viaWorkspace.data(),
                         viaWorkspace.size(), shared) ||
          !m.predictInto(x.data(), x.size(), viaFresh.data(), viaFresh.size(),
                         fresh)) {
        sized = false;
        break;
      }
      for (std::size_t o = 0; o < viaVector.size(); ++o) {
        // Exact equality on purpose: "close enough" is not the contract.
        if (viaVector[o] != viaWorkspace[o] || viaVector[o] != viaFresh[o]) {
          identical = false;
        }
      }
    }
    expect(sized, "batched predictInto succeeds for every step");
    expect(identical,
           "predictInto (reused AND fresh workspace) == predictVector bitwise");

    // Wrong output width is refused rather than writing past the caller's
    // buffer (the batched callers size `out` from their own plan).
    std::vector<double> tooSmall(1, 0.0);
    const std::vector<double> x{0.0, 0.0, 0.0};
    expect(!m.predictInto(x.data(), x.size(), tooSmall.data(), tooSmall.size(),
                          shared),
           "predictInto refuses a mismatched output width");
    expect(!m.predictInto(x.data(), x.size() - 1, tooSmall.data(),
                          m.outputNames().size(), shared),
           "predictInto refuses a mismatched input width");

    // A workspace is shape-agnostic: reusing the one just driven by a 3->2
    // model on a different model must not leak the previous shape.
    const std::string other = R"({
      "model": "generic_surrogate_v1",
      "input_features": ["x"],
      "output_features": ["y"],
      "layers": [{"weights": [[2.0]], "bias": [1.0], "activation": "none"}]
    })";
    const std::string otherPath = writeTemp(other, "test_generic_batched2.json");
    trech::ml::GenericSurrogate small;
    expect(small.load(otherPath), "second batched model should load");
    std::vector<double> reused(1, 0.0);
    const std::vector<double> sx{3.0};
    expect(small.predictInto(sx.data(), sx.size(), reused.data(), reused.size(),
                             shared),
           "a workspace from another model shape is reusable");
    expect(approx(reused[0], 7.0), "reused workspace gives the right value");
    std::remove(path.c_str());
    std::remove(otherPath.c_str());
  }

  // generic_surrogate_v3 set networks (DeepSets / message passing): the C++
  // evaluator must reproduce the NumPy reference outputs recorded with the
  // trained fixtures, be invariant to permuting element blocks, honour the
  // presence mask, and fail closed on malformed layouts.
  {
    const std::string dir =
        std::string(TRECH_SOURCE_DIR) + "/tests/fixtures/ml_set_networks/";
    std::ifstream expectedIn(dir + "expected.json");
    const auto expected = nlohmann::json::parse(expectedIn);
    const auto rows = expected.at("rows").get<std::vector<std::vector<double>>>();
    for (const char* kind : {"deepsets", "mpnn"}) {
      trech::ml::GenericSurrogate model;
      expect(model.load(dir + kind + ".json"), "v3 set network fixture loads");
      expect(std::string(model.networkKind()) == kind, "v3 network kind is reported");
      expect(model.modelId() == "generic_surrogate_v3", "v3 model id");
      const auto reference = expected.at("outputs").at(kind).get<std::vector<double>>();
      trech::ml::GenericSurrogate::Workspace workspace;
      std::vector<double> predicted(rows.size());
      bool all = true;
      double worst = 0.0;
      for (std::size_t r = 0; r < rows.size(); ++r) {
        double out = 0.0;
        all = model.predictInto(rows[r].data(), rows[r].size(), &out, 1, workspace) && all;
        predicted[r] = out;
        worst = std::max(worst, std::abs(out - reference[r]) / std::max(1.0, std::abs(reference[r])));
      }
      expect(all, "v3 predictions succeed on every fixture row");
      if (worst > 1e-9) std::fprintf(stderr, "  %s worst relative difference %.3g\n", kind, worst);
      expect(worst <= 1e-9, "v3 C++ evaluator matches the NumPy reference (1e-9)");
      for (const auto& pair : expected.at("permutation_pairs")) {
        const auto a = pair.at(0).get<std::size_t>(), b = pair.at(1).get<std::size_t>();
        expect(std::abs(predicted[a] - predicted[b]) <= 1e-12 * std::max(1.0, std::abs(predicted[a])),
               "v3 prediction is invariant to permuting element blocks");
      }
      // Named and positional paths share one implementation.
      std::unordered_map<std::string, double> named;
      const auto names = expected.at("inputs").get<std::vector<std::string>>();
      for (std::size_t i = 0; i < names.size(); ++i) named[names[i]] = rows[0][i];
      std::unordered_map<std::string, double> out;
      expect(model.predict(named, &out) && out.at("energy") == predicted[0],
             "v3 named prediction equals the positional one");
      // An absent element's coordinates must not matter.
      auto masked = rows.back();
      masked[3] = 123.0;  // p1_x of an element whose mask is 0
      masked[4] = -55.0;
      double maskedOut = 0.0;
      expect(model.predictInto(masked.data(), masked.size(), &maskedOut, 1, workspace) &&
                 maskedOut == predicted.back(),
             "v3 absent elements take no part in the prediction");
    }
    std::ifstream mpnnIn(dir + "mpnn.json");
    const auto mpnn = nlohmann::json::parse(mpnnIn);
    auto rejects = [&](nlohmann::json bad, const char* what) {
      trech::ml::GenericSurrogate model;
      const auto path = writeTemp(bad.dump(), "test_v3_bad.json");
      expect(!model.load(path) && !model.loaded(), what);
    };
    auto bad = mpnn;
    bad["network"]["elements"] = 3;
    rejects(bad, "v3 rejects a set layout that does not match the inputs");
    bad = mpnn;
    bad["network"]["kind"] = "transformer";
    rejects(bad, "v3 rejects an unknown network kind");
    bad = mpnn;
    bad["network"]["update"].push_back(bad["network"]["update"][0]);
    rejects(bad, "v3 rejects an update that is not exactly one layer");
    bad = mpnn;
    bad["network"]["relative_features"] = {7};
    rejects(bad, "v3 rejects relative features outside the element features");
    bad = mpnn;
    bad.erase("output_transforms");
    rejects(bad, "v3 requires output_transforms");
    bad = mpnn;
    bad["network"]["mask_feature"] = 9;
    rejects(bad, "v3 rejects a mask feature outside the element features");
    bad = mpnn;
    bad["model"] = "generic_surrogate_v1";
    rejects(bad, "a set network under a v1 header fails closed");
  }

  if (failures == 0) {
    std::printf("test_generic_surrogate: all checks passed\n");
    return 0;
  }
  std::fprintf(stderr, "test_generic_surrogate: %d check(s) failed\n", failures);
  return 1;
}
