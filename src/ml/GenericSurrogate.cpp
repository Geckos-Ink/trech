#include "trech/ml/GenericSurrogate.hpp"

#include "trech/core/Trace.hpp"
#include "trech/ml/MlTrace.hpp"
#include "trech/core/Provenance.hpp"

#include <torch/script.h>
#include <torch/torch.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <atomic>
#include <fstream>
#include <limits>
#include <sstream>
#include <utility>

#include <nlohmann/json.hpp>

#include <unordered_set>

namespace trech::ml {

namespace {

bool endsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// The 14 optics composition element slots (mirrors OpticsSurrogate); density is
// the implicit 15th input for ridge_optics_n_v1 models.
const char* const kOpticsElements[] = {"H",  "C",  "N", "O",  "F",
                                       "Na", "Mg", "Al", "Si", "P",
                                       "S",  "Cl", "I",  "other"};

}  // namespace

GenericSurrogate::GenericSurrogate() = default;
GenericSurrogate::~GenericSurrogate() = default;

GenericSurrogate::Activation GenericSurrogate::parseActivation(
    const std::string& name) {
  if (name == "relu") return Activation::kRelu;
  if (name == "silu" || name == "swish") return Activation::kSilu;
  if (name == "tanh") return Activation::kTanh;
  if (name == "sigmoid" || name == "logistic") return Activation::kSigmoid;
  return Activation::kNone;  // "none"/"linear"/identity/unknown
}

bool GenericSurrogate::parseLayers(const void* jsonArray, std::size_t inputs,
                                   std::vector<Layer>* out, const char* label) {
  const auto& array = *static_cast<const nlohmann::json*>(jsonArray);
  if (!array.is_array() || array.empty()) {
    note_ = std::string("generic model ") + label + " has no layers";
    return false;
  }
  std::size_t layerInputs = inputs;
  for (const auto& layerJson : array) {
    if (!layerJson.is_object() || !layerJson.contains("weights") ||
        !layerJson.at("weights").is_array() || !layerJson.contains("bias") ||
        !layerJson.at("bias").is_array()) {
      note_ = std::string("generic model ") + label + " layer missing weights|bias";
      return false;
    }
    const auto rows =
        layerJson.at("weights").get<std::vector<std::vector<double>>>();
    Layer layer;
    layer.bias = layerJson.at("bias").get<std::vector<double>>();
    layer.activation = parseActivation(
        layerJson.value("activation", std::string("none")));
    if (rows.empty() || rows.size() != layer.bias.size()) {
      note_ = std::string("generic model ") + label + " layer weights/bias size mismatch";
      return false;
    }
    for (const auto& row : rows) {
      if (row.size() != layerInputs) {
        note_ = std::string("generic model ") + label + " layer input width mismatch";
        return false;
      }
    }
    layer.rows = rows.size();
    layer.cols = layerInputs;
    // Transpose into the input-major layout the evaluation loop wants.
    layer.weights.assign(layer.rows * layer.cols, 0.0);
    for (std::size_t o = 0; o < layer.rows; ++o) {
      for (std::size_t i = 0; i < layer.cols; ++i) {
        layer.weights[i * layer.rows + o] = rows[o][i];
      }
    }
    layerInputs = layer.rows;  // this layer's output width
    out->push_back(std::move(layer));
  }
  return true;
}

bool GenericSurrogate::buildSetNetwork(const void* networkPtr, std::size_t nIn,
                                       std::size_t nOut) {
  const auto& n = *static_cast<const nlohmann::json*>(networkPtr);
  const std::string kind = n.value("kind", std::string());
  if (kind != "deepsets" && kind != "mpnn") {
    note_ = "v3 network.kind must be deepsets or mpnn";
    return false;
  }
  auto count = [&](const char* key, std::size_t fallback, bool required,
                   std::size_t* value) {
    if (!n.contains(key)) {
      *value = fallback;
      return !required;
    }
    if (!n.at(key).is_number_integer() || n.at(key).get<long long>() < 0) return false;
    *value = static_cast<std::size_t>(n.at(key).get<long long>());
    return true;
  };
  SetNetwork set;
  if (!count("elements", 0, true, &set.elements) ||
      !count("element_features", 0, true, &set.features) ||
      !count("context_features", 0, false, &set.context) || set.elements == 0 ||
      set.features == 0 || set.elements * set.features + set.context != nIn) {
    note_ = "v3 set layout (elements x element_features + context_features) "
            "does not match input_features";
    return false;
  }
  const std::string pool = n.value("pool", std::string("sum"));
  if (pool == "sum") set.pool = Pool::kSum;
  else if (pool == "mean") set.pool = Pool::kMean;
  else if (pool == "max") set.pool = Pool::kMax;
  else {
    note_ = "v3 pool must be sum, mean or max";
    return false;
  }
  if (n.contains("mask_feature") && !n.at("mask_feature").is_null()) {
    if (!count("mask_feature", 0, true, &set.maskFeature) ||
        set.maskFeature >= set.features) {
      note_ = "v3 mask_feature must index an element feature";
      return false;
    }
    set.hasMask = true;
  }
  if (!n.contains("phi") || !parseLayers(&n.at("phi"), set.features, &set.phi, "phi")) {
    if (!n.contains("phi")) note_ = "v3 network needs phi layers";
    return false;
  }
  set.hidden = set.phi.back().rows;
  if (!n.contains("rho") ||
      !parseLayers(&n.at("rho"), set.hidden + set.context, &set.rho, "rho")) {
    if (!n.contains("rho")) note_ = "v3 network needs rho layers";
    return false;
  }
  if (set.rho.back().rows != nOut) {
    note_ = "v3 rho output width != output_features";
    return false;
  }
  if (kind == "mpnn") {
    if (!n.contains("rounds") || !n.at("rounds").is_number_integer() ||
        n.at("rounds").get<int>() < 1 || n.at("rounds").get<int>() > 16) {
      note_ = "mpnn rounds must be an integer in [1, 16]";
      return false;
    }
    set.rounds = n.at("rounds").get<int>();
    if (n.contains("relative_features")) {
      const auto& rel = n.at("relative_features");
      if (!rel.is_array()) {
        note_ = "mpnn relative_features must be an array";
        return false;
      }
      for (const auto& v : rel) {
        if (!v.is_number_integer() || v.get<long long>() < 0 ||
            static_cast<std::size_t>(v.get<long long>()) >= set.features) {
          note_ = "mpnn relative_features must index element features";
          return false;
        }
        set.relative.push_back(static_cast<std::size_t>(v.get<long long>()));
      }
    }
    const std::string aggregate = n.value("aggregate", std::string("mean"));
    if (aggregate != "mean" && aggregate != "sum") {
      note_ = "mpnn aggregate must be sum or mean";
      return false;
    }
    set.meanAggregate = aggregate == "mean";
    if (!n.contains("message") ||
        !parseLayers(&n.at("message"), 2 * set.hidden + set.relative.size(),
                     &set.message, "message") ||
        set.message.back().rows != set.hidden) {
      if (note_.empty() || note_.find("message") == std::string::npos)
        note_ = "mpnn message layers must map [h_i, h_j, rel] to the state width";
      return false;
    }
    if (!n.contains("update") ||
        !parseLayers(&n.at("update"), 2 * set.hidden, &set.update, "update") ||
        set.update.size() != 1 || set.update.back().rows != set.hidden) {
      note_ = "mpnn update must be one layer mapping [h_i, m_i] to the state width";
      return false;
    }
    networkKind_ = NetworkKind::kMpnn;
  } else {
    networkKind_ = NetworkKind::kDeepSets;
  }
  set_ = std::move(set);
  return true;
}

const char* GenericSurrogate::networkKind() const {
  switch (networkKind_) {
    case NetworkKind::kDeepSets:
      return "deepsets";
    case NetworkKind::kMpnn:
      return "mpnn";
    case NetworkKind::kDense:
      break;
  }
  return "dense";
}

GenericSurrogate::SetLayout GenericSurrogate::setLayout() const {
  SetLayout layout;
  if (networkKind_ == NetworkKind::kDense) return layout;
  layout.elements = set_.elements;
  layout.features = set_.features;
  layout.context = set_.context;
  layout.hasMask = set_.hasMask;
  layout.maskFeature = set_.maskFeature;
  return layout;
}

bool GenericSurrogate::parseGroupLift(const void* jsonPtr) {
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  groupLift_ = GroupLift{};
  if (!j.contains("group_lift")) return true;
  const auto& g = j.at("group_lift");
  auto fail = [&](const std::string& why) {
    note_ = "group_lift: " + why;
    groupLift_ = GroupLift{};
    return false;
  };
  if (!g.is_object()) return fail("must be an object");
  GroupLift lift;
  lift.declared = true;
  lift.memberPrefix = g.value("member_prefix", std::string("m"));
  if (lift.memberPrefix.empty()) return fail("member_prefix must be non-empty");
  // Member feature names come from the slot-0 block; every slot must repeat
  // them in the same order, so the slot index is the only thing that varies.
  for (std::size_t f = 0; f < set_.features; ++f) {
    const std::string prefix = lift.memberPrefix + "0_";
    const std::string& name = inputNames_[f];
    if (name.compare(0, prefix.size(), prefix) != 0 || name.size() == prefix.size()) {
      return fail("input " + name + " does not follow <prefix><slot>_<feature>");
    }
    lift.memberFeatures.push_back(name.substr(prefix.size()));
  }
  for (std::size_t e = 1; e < set_.elements; ++e) {
    for (std::size_t f = 0; f < set_.features; ++f) {
      const std::string expected =
          lift.memberPrefix + std::to_string(e) + "_" + lift.memberFeatures[f];
      if (inputNames_[e * set_.features + f] != expected) {
        return fail("input " + inputNames_[e * set_.features + f] + " should be " + expected);
      }
    }
  }
  if (g.contains("member_features")) {
    if (!g.at("member_features").is_array() ||
        g.at("member_features").get<std::vector<std::string>>() != lift.memberFeatures) {
      return fail("member_features disagrees with the input names");
    }
  }
  std::unordered_set<std::string> unique(lift.memberFeatures.begin(), lift.memberFeatures.end());
  if (unique.size() != lift.memberFeatures.size()) return fail("duplicate member feature");
  if (!set_.hasMask || lift.memberFeatures[set_.maskFeature] != "present") {
    return fail("the set mask must be the member feature named present");
  }
  for (std::size_t i = set_.elements * set_.features; i < inputNames_.size(); ++i) {
    lift.contextFeatures.push_back(inputNames_[i]);
  }
  if (g.contains("cell_size") && !g.at("cell_size").is_null()) {
    if (!g.at("cell_size").is_number() || !(g.at("cell_size").get<double>() > 0.0) ||
        !std::isfinite(g.at("cell_size").get<double>())) {
      return fail("cell_size must be a positive finite number");
    }
    lift.cellSize = g.at("cell_size").get<double>();
  }
  if (g.contains("length") && !g.at("length").is_null()) {
    if (!g.at("length").is_number() || !(g.at("length").get<double>() > 0.0) ||
        !std::isfinite(g.at("length").get<double>())) {
      return fail("length must be a positive finite number");
    }
    lift.length = g.at("length").get<double>();
  }
  lift.lengthUnit = g.value("length_unit", std::string());
  // `latent_outputs` names the outputs that are learned latents (an array, as
  // the trainer writes it) or flags all of them (a boolean).
  if (g.contains("latent_outputs")) {
    const auto& latent = g.at("latent_outputs");
    if (latent.is_boolean()) {
      lift.latentOutputs = latent.get<bool>();
    } else if (latent.is_array()) {
      for (const auto& name : latent) {
        if (!name.is_string() ||
            std::find(outputNames_.begin(), outputNames_.end(), name.get<std::string>()) ==
                outputNames_.end()) {
          return fail("latent_outputs must name outputs");
        }
      }
      lift.latentOutputs = !latent.empty();
    } else {
      return fail("latent_outputs must be a boolean or an array of output names");
    }
  }
  groupLift_ = std::move(lift);
  return true;
}

bool GenericSurrogate::buildFromGeneric(const void* jsonPtr) {
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  const std::string kindName = j.value("model", std::string());
  const bool setNetwork = kindName == "generic_surrogate_v3";
  const bool encoded = kindName == "generic_surrogate_v2" || setNetwork;
  // v2/v3 nest their network so an older reader fails closed rather than
  // silently interpreting a log-space prediction (or a set network's element
  // blocks) as a plain dense model.
  if (encoded && (!j.contains("network") || !j.at("network").is_object())) {
    note_ = "v2/v3 model requires a nested network";
    return false;
  }
  const auto& network = encoded ? j.at("network") : j;
  if (!j.contains("input_features") || !j.at("input_features").is_array() ||
      !j.contains("output_features") || !j.at("output_features").is_array() ||
      (!setNetwork && (!network.contains("layers") || !network.at("layers").is_array()))) {
    note_ = "generic model missing input_features|output_features|layers";
    return false;
  }
  inputNames_ = j.at("input_features").get<std::vector<std::string>>();
  outputNames_ = j.at("output_features").get<std::vector<std::string>>();
  const std::size_t nIn = inputNames_.size();
  const std::size_t nOut = outputNames_.size();
  if (nIn == 0 || nOut == 0) {
    note_ = "generic model has empty input/output feature list";
    return false;
  }

  auto readScaler = [&](const char* key, std::size_t len, double fill,
                        std::vector<double>& out) -> bool {
    if (!j.contains(key)) {
      out.assign(len, fill);
      return true;
    }
    if (!j.at(key).is_array() || j.at(key).size() != len) {
      note_ = std::string("generic model ") + key + " wrong length";
      return false;
    }
    out = j.at(key).get<std::vector<double>>();
    return true;
  };
  if (!readScaler("input_mean", nIn, 0.0, inputMean_) ||
      !readScaler("input_std", nIn, 1.0, inputStd_) ||
      !readScaler("output_mean", nOut, 0.0, outputMean_) ||
      !readScaler("output_std", nOut, 1.0, outputStd_)) {
    return false;
  }
  for (double& s : inputStd_) {
    if (std::abs(s) < 1e-12) s = 1.0;
  }

  outputTransforms_.assign(nOut, OutputTransform::kIdentity);
  if (j.contains("output_transforms")) {
    const auto& transforms = j.at("output_transforms");
    if (!encoded || !transforms.is_array() || transforms.size() != nOut) {
      note_ = "output_transforms requires v2 and one entry per output";
      return false;
    }
    for (std::size_t o = 0; o < nOut; ++o) {
      if (!transforms[o].is_string() ||
          (transforms[o] != "identity" && transforms[o] != "exp" &&
           transforms[o] != "sigmoid")) {
        note_ = "unsupported output transform";
        return false;
      }
      if (transforms[o] == "exp") outputTransforms_[o] = OutputTransform::kExp;
      if (transforms[o] == "sigmoid") outputTransforms_[o] = OutputTransform::kSigmoid;
    }
  } else if (encoded) {
    note_ = "v2/v3 model requires output_transforms";
    return false;
  }

  if (setNetwork) {
    if (!buildSetNetwork(&network, nIn, nOut)) return false;
    // Hypothesis of Trech.Methods.SetPool (formal/Trech/Methods/SetPool.lean): the network sees
    // each element only through shared phi/message weights, so permuting element blocks permutes
    // the standardised inputs only if every slot shares its feature's input_mean and input_std.
    // A model whose slots differ would not be permutation invariant; fail closed.
    for (std::size_t e = 1; e < set_.elements; ++e) {
      for (std::size_t f = 0; f < set_.features; ++f) {
        const std::size_t i = e * set_.features + f;
        if (inputMean_[i] != inputMean_[f] || inputStd_[i] != inputStd_[f]) {
          note_ = "v3 element slots must share input_mean/input_std per element feature "
                  "(slot " + std::to_string(e) + ", feature " + std::to_string(f) + ")";
          return false;
        }
      }
    }
    if (!parseGroupLift(&j)) return false;
  } else if (j.contains("group_lift")) {
    note_ = "group_lift requires a generic_surrogate_v3 set network";
    return false;
  } else if (network.contains("basis")) {
    if (!encoded) {
      note_ = "network.basis requires generic_surrogate_v2";
      return false;
    }
    if (!parseBasis(&network.at("basis"), nIn, nOut)) return false;
    if (!parseLayers(&network.at("layers"), basisNetworkInputs_.size(), &layers_, "dense")) {
      layers_.clear();
      return false;
    }
    if (layers_.back().rows != basisChannelMean_.size()) {
      note_ = "basis network final layer width != basis channel count";
      layers_.clear();
      return false;
    }
  } else {
    if (!parseLayers(&network.at("layers"), nIn, &layers_, "dense")) {
      layers_.clear();
      return false;
    }
    if (layers_.back().rows != nOut) {
      note_ = "generic model final layer width != output_features";
      return false;
    }
  }
  loadInputDomain(&j, nIn);
  if (!loadRoutingDomain(&j)) {
    layers_.clear();
    return false;
  }
  loadTrainingProvenance(&j);
  modelId_ = j.value("model", std::string("generic_surrogate_v1"));
  {
    static std::atomic<std::uint64_t> serials{0};
    loadSerial_ = ++serials;
  }
  valid_ = true;
  note_ = "generic model loaded (" + std::to_string(nIn) + " in -> " +
          std::to_string(nOut) + " out, " +
          (setNetwork ? std::string(networkKind()) + " over " +
                            std::to_string(set_.elements) + " elements"
                      : std::to_string(layers_.size()) + " layer(s)") +
          (hasBasis_ ? ", basis head over " + std::to_string(basisChannelMean_.size()) +
                           " coefficient channel(s)"
                     : std::string()) +
          (domainMeasured_ ? ", measured domain" : "") + ")";
  return true;
}

bool GenericSurrogate::parseBasis(const void* basisPtr, std::size_t nIn, std::size_t nOut) {
  const auto& basis = *static_cast<const nlohmann::json*>(basisPtr);
  auto fail = [this](const std::string& why) {
    hasBasis_ = false;
    basisNetworkInputs_.clear();
    basisChannelMean_.clear();
    basisChannelStd_.clear();
    basisOutputs_.clear();
    basisTermInput_.clear();
    note_ = "network.basis " + why;
    return false;
  };
  if (!basis.is_object() || !basis.contains("network_inputs") ||
      !basis.at("network_inputs").is_array() || !basis.contains("outputs") ||
      !basis.at("outputs").is_array() || basis.at("outputs").size() != nOut) {
    return fail("needs network_inputs and one outputs entry per output feature");
  }
  auto indexOf = [this](const nlohmann::json& name) -> long {
    if (!name.is_string()) return -1;
    const auto it = std::find(inputNames_.begin(), inputNames_.end(), name.get<std::string>());
    return it == inputNames_.end() ? -1 : static_cast<long>(it - inputNames_.begin());
  };
  std::vector<bool> isNetwork(nIn, false);
  for (const auto& name : basis.at("network_inputs")) {
    const long i = indexOf(name);
    if (i < 0 || isNetwork[static_cast<std::size_t>(i)]) {
      return fail("network_inputs must name distinct input features");
    }
    isNetwork[static_cast<std::size_t>(i)] = true;
    basisNetworkInputs_.push_back(static_cast<std::size_t>(i));
  }
  if (basisNetworkInputs_.empty()) return fail("needs at least one network input");
  basisTermInput_.assign(nIn, false);
  std::size_t channels = 0;
  for (std::size_t o = 0; o < nOut; ++o) {
    const auto& entry = basis.at("outputs")[o];
    if (!entry.is_object() || !entry.contains("terms") || !entry.at("terms").is_array()) {
      return fail("outputs entries need a terms array");
    }
    BasisOutput out;
    out.firstChannel = channels;
    for (const auto& name : entry.at("terms")) {
      const long i = indexOf(name);
      // A term is multiplied, never fed to the network: that is what makes the
      // response exactly linear in it (and why coverage skips it).
      if (i < 0 || isNetwork[static_cast<std::size_t>(i)]) {
        return fail("terms must name input features that are not network inputs");
      }
      if (std::find(out.terms.begin(), out.terms.end(), static_cast<std::size_t>(i)) !=
          out.terms.end()) {
        return fail("terms repeat an input");
      }
      out.terms.push_back(static_cast<std::size_t>(i));
      basisTermInput_[static_cast<std::size_t>(i)] = true;
    }
    if (entry.contains("bias") && !entry.at("bias").is_boolean()) {
      return fail("bias must be a boolean");
    }
    out.bias = entry.value("bias", false);
    if (out.terms.empty() && !out.bias) return fail("an output needs terms or a bias");
    if (outputTransforms_[o] != OutputTransform::kIdentity) {
      return fail("outputs must use the identity transform");
    }
    channels += out.terms.size() + (out.bias ? 1 : 0);
    basisOutputs_.push_back(std::move(out));
  }
  for (std::size_t i = 0; i < nIn; ++i) {
    if (!isNetwork[i] && !basisTermInput_[i]) {
      return fail("input " + inputNames_[i] + " is neither a network input nor a term");
    }
  }
  auto numbers = [&](const char* key, std::vector<double>* out) {
    if (!basis.contains(key) || !basis.at(key).is_array() || basis.at(key).size() != channels) {
      return false;
    }
    for (const auto& v : basis.at(key)) {
      if (!v.is_number() || !std::isfinite(v.get<double>())) return false;
      out->push_back(v.get<double>());
    }
    return true;
  };
  if (!numbers("channel_mean", &basisChannelMean_) || !numbers("channel_std", &basisChannelStd_)) {
    return fail("channel_mean/channel_std must be finite arrays, one per coefficient channel");
  }
  // The head replaces output destandardisation: a non-trivial output scaler would
  // be silently ignored, so it is refused instead.
  for (std::size_t o = 0; o < nOut; ++o) {
    if (outputMean_[o] != 0.0 || outputStd_[o] != 1.0) {
      return fail("models leave output_mean/output_std at 0/1");
    }
  }
  hasBasis_ = true;
  return true;
}

bool GenericSurrogate::loadRoutingDomain(const void* jsonPtr) {
  routingDomain_ = RoutingDomain{};
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  if (!j.contains("routing_domain")) return true;
  const auto& block = j.at("routing_domain");
  auto fail = [this](const std::string& why) {
    routingDomain_ = RoutingDomain{};
    note_ = "routing_domain " + why;
    return false;
  };
  if (!block.is_object() || !block.contains("features") || !block.at("features").is_array() ||
      block.at("features").empty()) {
    return fail("needs a non-empty features array");
  }
  RoutingDomain domain;
  for (const auto& name : block.at("features")) {
    if (!name.is_string() || name.get<std::string>().empty()) return fail("features must be names");
    domain.features.push_back(name.get<std::string>());
  }
  const std::size_t n = domain.features.size();
  auto numbers = [&](const char* key, std::vector<double>* out, bool required) {
    if (!block.contains(key)) return !required;
    const auto& values = block.at(key);
    if (!values.is_array() || values.size() != n) return false;
    for (const auto& v : values) {
      if (!v.is_number() || !std::isfinite(v.get<double>())) return false;
      out->push_back(v.get<double>());
    }
    return true;
  };
  if (!numbers("min", &domain.min, true) || !numbers("max", &domain.max, true) ||
      !numbers("scale", &domain.scale, false)) {
    return fail("min/max/scale must be finite arrays matching features");
  }
  for (std::size_t i = 0; i < n; ++i) {
    if (domain.min[i] > domain.max[i]) return fail("min exceeds max for " + domain.features[i]);
  }
  if (domain.scale.empty()) {
    for (std::size_t i = 0; i < n; ++i) domain.scale.push_back(domain.max[i] - domain.min[i]);
  }
  for (double& s : domain.scale) s = std::max(s, 1e-12);
  routingDomain_ = std::move(domain);
  return true;
}

bool GenericSurrogate::inputRange(std::size_t i, double* lo, double* hi) const {
  if (i >= inputNames_.size()) return false;
  if (inputMin_.size() > i && inputMax_.size() > i) {
    *lo = inputMin_[i];
    *hi = inputMax_[i];
    return true;
  }
  const double mean = i < inputMean_.size() ? inputMean_[i] : 0.0;
  const double sd = i < inputStd_.size() ? inputStd_[i] : 1.0;
  const double radius = i < inputDomainRadius_.size() ? inputDomainRadius_[i]
                                                      : kDefaultStandardizedDomainRadius;
  *lo = mean - radius * sd;
  *hi = mean + radius * sd;
  return true;
}

void GenericSurrogate::loadInputDomain(const void* jsonPtr, std::size_t nIn) {
  // Default: no measured hull -> a heuristic radius for every input, no range
  // or occupancy histogram (so the starved-region signal stays off).
  domainMeasured_ = false;
  inputDomainRadius_.assign(nIn, kDefaultStandardizedDomainRadius);
  inputMin_.clear();
  inputMax_.clear();
  occupancyCounts_.clear();
  occupancyBins_ = 0;
  jointCenters_.clear();
  jointCenterCount_ = 0;
  jointRadius_ = 0.0;
  if (!jsonPtr) {
    return;
  }
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  if (!j.contains("input_domain") || !j.at("input_domain").is_object()) {
    return;
  }
  const auto& dom = j.at("input_domain");
  if (dom.contains("standardized_radius")) {
    const auto& r = dom.at("standardized_radius");
    if (r.is_number()) {
      inputDomainRadius_.assign(nIn, std::max(0.0, r.get<double>()));
      domainMeasured_ = true;
    } else if (r.is_array() && r.size() == nIn) {
      inputDomainRadius_ = r.get<std::vector<double>>();
      for (double& v : inputDomainRadius_) {
        v = std::max(0.0, v);
      }
      domainMeasured_ = true;
    }
    // A malformed/length-mismatched radius leaves the heuristic default in place.
  }

  // Per-feature training range + occupancy histogram (the starved-region signal:
  // a value in-range but in an empty bin is a hole the model interpolated).
  auto readVec = [&](const char* key, std::vector<double>& out) {
    if (dom.contains(key) && dom.at(key).is_array() &&
        dom.at(key).size() == nIn) {
      out = dom.at(key).get<std::vector<double>>();
    }
  };
  readVec("input_min", inputMin_);
  readVec("input_max", inputMax_);
  if (dom.contains("occupancy") && dom.at("occupancy").is_object() &&
      inputMin_.size() == nIn && inputMax_.size() == nIn) {
    const auto& occ = dom.at("occupancy");
    const int bins = occ.value("bins", 0);
    if (bins > 0 && occ.contains("counts") && occ.at("counts").is_array() &&
        occ.at("counts").size() == nIn) {
      std::vector<std::vector<int>> counts;
      counts.reserve(nIn);
      bool ok = true;
      for (const auto& row : occ.at("counts")) {
        if (!row.is_array() || row.size() != static_cast<std::size_t>(bins)) {
          ok = false;
          break;
        }
        if (std::any_of(row.begin(), row.end(), [](const auto& count) {
              return !count.is_number_integer() || count < 0 || count > std::numeric_limits<int>::max();
            })) {
          ok = false;
          break;
        }
        counts.push_back(row.get<std::vector<int>>());
      }
      if (ok) {
        occupancyCounts_ = std::move(counts);
        occupancyBins_ = bins;
      }
    }
  }

  // Joint (multivariate) training reference: a covering set of standardized
  // training rows plus the distance that covers the training set's own
  // quantile.  Both blocks above are per-feature and cannot see a point that is
  // in range on every axis yet far from every training point.
  if (dom.contains("joint") && dom.at("joint").is_object()) {
    const auto& joint = dom.at("joint");
    const double radius = joint.value("radius", -1.0);
    if (radius >= 0.0 && joint.contains("centers") &&
        joint.at("centers").is_array()) {
      std::vector<double> flat;
      std::size_t count = 0;
      bool ok = true;
      for (const auto& center : joint.at("centers")) {
        if (!center.is_array() || center.size() != nIn) {
          ok = false;  // a malformed reference is ignored, never half-applied
          break;
        }
        for (const auto& value : center) {
          if (!value.is_number()) {
            ok = false;
            break;
          }
          flat.push_back(value.get<double>());
        }
        if (!ok) {
          break;
        }
        ++count;
      }
      if (ok && count > 0) {
        jointCenters_ = std::move(flat);
        jointCenterCount_ = count;
        jointRadius_ = radius;
      }
    }
  }
}

void GenericSurrogate::loadTrainingProvenance(const void* jsonPtr) {
  trainedScaleBands_.clear();
  hasHoldout_ = false;
  holdoutR2Min_ = 0.0;
  holdoutSamples_ = 0;
  outputAccuracy_.clear();
  hasOutputAccuracy_ = false;
  if (!jsonPtr) {
    return;
  }
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  // Dimension-scale band(s) the training data came from (harvester tags each
  // run); used by the cascade to flag a stage applied off its trained band.
  if (j.contains("trained_scale_bands") &&
      j.at("trained_scale_bands").is_array()) {
    for (const auto& b : j.at("trained_scale_bands")) {
      if (b.is_string()) {
        trainedScaleBands_.push_back(b.get<std::string>());
      }
    }
  }
  // Held-out accuracy carried with the model (grade-the-gap). Require r2_min so
  // a partial/malformed block is treated as "no metrics" rather than a fake 0.
  if (j.contains("holdout") && j.at("holdout").is_object()) {
    const auto& h = j.at("holdout");
    if (h.contains("r2_min") && h.at("r2_min").is_number()) {
      holdoutR2Min_ = h.at("r2_min").get<double>();
      holdoutSamples_ = h.value("n", 0);
      hasHoldout_ = true;
    }
    // Per-output split: `r2`/`mae`/`rmse` are name->value objects keyed by
    // output feature. Each is optional and read independently, so a model
    // trained before a metric existed reports the ones it has and nothing more.
    outputAccuracy_.assign(outputNames_.size(), OutputAccuracy{});
    auto readMetric = [&](const char* key, bool OutputAccuracy::*present,
                          double OutputAccuracy::*value) {
      if (!h.contains(key) || !h.at(key).is_object()) {
        return;
      }
      const auto& block = h.at(key);
      for (std::size_t o = 0; o < outputNames_.size(); ++o) {
        const auto it = block.find(outputNames_[o]);
        if (it != block.end() && it->is_number()) {
          outputAccuracy_[o].*present = true;
          outputAccuracy_[o].*value = it->get<double>();
          hasOutputAccuracy_ = true;
        }
      }
    };
    readMetric("r2", &OutputAccuracy::hasR2, &OutputAccuracy::r2);
    readMetric("mae", &OutputAccuracy::hasMeanAbsoluteError,
               &OutputAccuracy::meanAbsoluteError);
    readMetric("rmse", &OutputAccuracy::hasRootMeanSquaredError,
               &OutputAccuracy::rootMeanSquaredError);
  }
  // Optional calibrated prediction interval: {nominal_coverage in (0,1),
  // half_width: {output: value >= 0}}. Independent of `holdout`; a block
  // without a valid nominal coverage is ignored (no coverage claim -> no
  // interval), and a negative or non-finite half-width is skipped per output.
  if (j.contains("prediction_interval") &&
      j.at("prediction_interval").is_object()) {
    const auto& pi = j.at("prediction_interval");
    const bool coverageOk = pi.contains("nominal_coverage") &&
                            pi.at("nominal_coverage").is_number();
    const double coverage =
        coverageOk ? pi.at("nominal_coverage").get<double>() : 0.0;
    if (coverageOk && coverage > 0.0 && coverage < 1.0 &&
        pi.contains("half_width") && pi.at("half_width").is_object()) {
      if (outputAccuracy_.size() != outputNames_.size()) {
        outputAccuracy_.assign(outputNames_.size(), OutputAccuracy{});
      }
      const auto& block = pi.at("half_width");
      for (std::size_t o = 0; o < outputNames_.size(); ++o) {
        const auto it = block.find(outputNames_[o]);
        if (it == block.end() || !it->is_number()) continue;
        const double width = it->get<double>();
        if (!std::isfinite(width) || width < 0.0) continue;
        outputAccuracy_[o].hasIntervalHalfWidth = true;
        outputAccuracy_[o].intervalHalfWidth = width;
        outputAccuracy_[o].intervalCoverage = coverage;
        hasOutputAccuracy_ = true;
      }
    }
    // Optional normalized interval: {scale: "offset_plus_abs_prediction",
    // offset: {output: > 0}, quantile: {output: >= 0}}. An unknown scale, or an
    // output without a finite positive offset and finite non-negative quantile,
    // carries no normalized interval (the marginal one above is unaffected).
    if (coverageOk && coverage > 0.0 && coverage < 1.0 &&
        pi.contains("normalized") && pi.at("normalized").is_object()) {
      const auto& norm = pi.at("normalized");
      const bool knownScale = norm.contains("scale") && norm.at("scale").is_string() &&
                              norm.at("scale").get<std::string>() == "offset_plus_abs_prediction";
      if (knownScale && norm.contains("offset") && norm.at("offset").is_object() &&
          norm.contains("quantile") && norm.at("quantile").is_object()) {
        if (outputAccuracy_.size() != outputNames_.size()) {
          outputAccuracy_.assign(outputNames_.size(), OutputAccuracy{});
        }
        const auto& offsets = norm.at("offset");
        const auto& quantiles = norm.at("quantile");
        for (std::size_t o = 0; o < outputNames_.size(); ++o) {
          const auto off = offsets.find(outputNames_[o]);
          const auto q = quantiles.find(outputNames_[o]);
          if (off == offsets.end() || q == quantiles.end() || !off->is_number() || !q->is_number()) continue;
          const double offset = off->get<double>(), quantile = q->get<double>();
          if (!std::isfinite(offset) || offset <= 0.0 || !std::isfinite(quantile) || quantile < 0.0) continue;
          outputAccuracy_[o].hasNormalizedInterval = true;
          outputAccuracy_[o].intervalScaleOffset = offset;
          outputAccuracy_[o].intervalScaleQuantile = quantile;
          outputAccuracy_[o].intervalCoverage = coverage;
          hasOutputAccuracy_ = true;
        }
      }
    }
  }
  if (!hasOutputAccuracy_) {
    outputAccuracy_.clear();
  }
}

GenericSurrogate::OutputAccuracy GenericSurrogate::outputAccuracy(
    std::size_t outputIndex) const {
  if (outputIndex < outputAccuracy_.size()) {
    return outputAccuracy_[outputIndex];
  }
  return OutputAccuracy{};  // absent, never a fabricated 0
}

bool GenericSurrogate::buildFromRidge(const void* jsonPtr) {
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  // ridge_optics_n_v1: standardised linear n = bias + sum w_i (x_i-mean_i)/std_i
  // over 14 element slots + density.
  const std::size_t n = sizeof(kOpticsElements) / sizeof(kOpticsElements[0]) + 1;
  auto readVec = [&](const char* key, std::vector<double>& out) -> bool {
    if (!j.contains(key) || !j.at(key).is_array() || j.at(key).size() != n) {
      return false;
    }
    out = j.at(key).get<std::vector<double>>();
    return true;
  };
  std::vector<double> weights, mean, std_;
  if (!readVec("weights", weights) || !readVec("mean", mean) ||
      !readVec("std", std_)) {
    note_ = "ridge_optics_n_v1 missing/wrong-length weights|mean|std";
    return false;
  }
  inputNames_.assign(kOpticsElements,
                     kOpticsElements + (n - 1));
  inputNames_.push_back("density_gcm3");
  outputNames_ = {"refractive_index"};
  inputMean_ = mean;
  inputStd_ = std_;
  for (double& s : inputStd_) {
    if (std::abs(s) < 1e-12) s = 1.0;
  }
  outputMean_ = {0.0};
  outputStd_ = {1.0};
  Layer layer;
  layer.rows = 1;
  layer.cols = weights.size();
  layer.weights = std::move(weights);
  layer.bias = {j.value("bias", 0.0)};
  layer.activation = Activation::kNone;
  layers_.push_back(std::move(layer));
  loadInputDomain(&j, n);  // ridge models carry no hull today -> heuristic
  modelId_ = "ridge_optics_n_v1";
  valid_ = true;
  note_ = "ridge optics model loaded as generic (n)";
  return true;
}

bool GenericSurrogate::buildFromLogistic(const void* jsonPtr) {
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  if (!j.contains("feature_names") || !j.at("feature_names").is_array()) {
    note_ = "logistic_stratifier_v1 missing feature_names";
    return false;
  }
  inputNames_ = j.at("feature_names").get<std::vector<std::string>>();
  const std::size_t n = inputNames_.size();
  auto readVec = [&](const char* key, std::vector<double>& out) -> bool {
    if (!j.contains(key) || !j.at(key).is_array() || j.at(key).size() != n) {
      return false;
    }
    out = j.at(key).get<std::vector<double>>();
    return true;
  };
  std::vector<double> weights, mean, std_;
  if (!readVec("weights", weights) || !readVec("mean", mean) ||
      !readVec("std", std_)) {
    note_ = "logistic_stratifier_v1 missing/wrong-length weights|mean|std";
    return false;
  }
  outputNames_ = {"p_exceptional"};
  inputMean_ = mean;
  inputStd_ = std_;
  for (double& s : inputStd_) {
    if (std::abs(s) < 1e-12) s = 1.0;
  }
  outputMean_ = {0.0};
  outputStd_ = {1.0};
  Layer layer;
  layer.rows = 1;
  layer.cols = weights.size();
  layer.weights = std::move(weights);
  layer.bias = {j.value("bias", 0.0)};
  layer.activation = Activation::kSigmoid;
  layers_.push_back(std::move(layer));
  loadInputDomain(&j, n);  // stratifier models carry no hull today -> heuristic
  modelId_ = "logistic_stratifier_v1";
  valid_ = true;
  note_ = "logistic stratifier model loaded as generic (p_exceptional)";
  return true;
}

bool GenericSurrogate::loadJson(const std::string& bytes) {
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(bytes);
  } catch (const std::exception& e) {
    note_ = std::string("model json parse failed: ") + e.what();
    return false;
  }
  const std::string kind = j.value("model", std::string(""));
  bool built = false;
  if (kind == "ridge_optics_n_v1") {
    built = buildFromRidge(&j);
  } else if (kind == "logistic_stratifier_v1") {
    built = buildFromLogistic(&j);
  } else if (kind.empty() || kind == "generic_surrogate_v1" || kind == "generic_surrogate_v2" ||
             kind == "generic_surrogate_v3") {
    built = buildFromGeneric(&j);
  } else {
    note_ = "unsupported generic model schema: " + kind;
    return false;
  }
  if (!built) return false;
  if (!readFeatureUnits(&j)) {
    note_ = "feature_units requires complete named input/output unit maps";
    valid_ = false;
    return false;
  }
  return true;
}

bool GenericSurrogate::readFeatureUnits(const void* jsonPtr) {
  const auto& j = *static_cast<const nlohmann::json*>(jsonPtr);
  if (!j.contains("feature_units")) return true;
  const auto& units = j.at("feature_units");
  auto readUnits = [&](const char* side, const std::vector<std::string>& names,
                       std::unordered_map<std::string, std::string>& result) {
    if (!units.is_object() || units.size() != 2 || !units.contains(side) ||
        !units.at(side).is_object() || units.at(side).size() != names.size()) return false;
    for (const auto& name : names) {
      const auto& map = units.at(side);
      if (!map.contains(name) || !map.at(name).is_string()) return false;
      const auto label = map.at(name).get<std::string>();
      if (label.find_first_not_of(" \t\r\n\f\v") == std::string::npos ||
          label.find('\0') != std::string::npos || !result.emplace(name, label).second) return false;
    }
    return true;
  };
  if (!readUnits("inputs", inputNames_, inputUnits_) ||
      !readUnits("outputs", outputNames_, outputUnits_)) {
    inputUnits_.clear();
    outputUnits_.clear();
    return false;
  }
  return true;
}

bool GenericSurrogate::loadTorchIoSidecar(const std::string& moduleSha256) try {
  const std::string sidecarPath = modelPath_ + ".io.json";
  std::ifstream in(sidecarPath, std::ios::binary);
  if (!in) {
    return true;  // no sidecar: a positional-only module, as before
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
  const std::string where = "TorchScript IO sidecar " + sidecarPath + ": ";
  if (in.bad()) {
    note_ = where + "cannot be read";
    return false;
  }
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(bytes);
  } catch (const std::exception& e) {
    note_ = where + "JSON parse failed: " + e.what();
    return false;
  }
  if (!j.is_object() || j.value("schema", std::string()) != "trech_torchscript_io_v1") {
    note_ = where + "schema must be trech_torchscript_io_v1";
    return false;
  }
  // The sidecar describes one exact module: a retrained or replaced `.pt`
  // next to an old sidecar must not inherit its names or accuracy.
  if (!j.contains("model_sha256") || !j.at("model_sha256").is_string() ||
      j.at("model_sha256").get<std::string>() != moduleSha256) {
    note_ = where + "model_sha256 does not match the loaded module bytes";
    return false;
  }
  auto readNames = [&](const char* key, std::vector<std::string>* names) {
    if (!j.contains(key) || !j.at(key).is_array() || j.at(key).empty()) return false;
    std::unordered_set<std::string> seen;
    for (const auto& name : j.at(key)) {
      if (!name.is_string() || name.get<std::string>().empty() ||
          !seen.insert(name.get<std::string>()).second) return false;
      names->push_back(name.get<std::string>());
    }
    return true;
  };
  if (!readNames("input_features", &inputNames_) ||
      !readNames("output_features", &outputNames_)) {
    inputNames_.clear();
    outputNames_.clear();
    note_ = where + "input_features/output_features must be non-empty lists of unique names";
    return false;
  }
  if (!readFeatureUnits(&j)) {
    inputNames_.clear();
    outputNames_.clear();
    note_ = where + "feature_units requires complete named input/output unit maps";
    return false;
  }
  if (j.contains("input_domain")) {
    const auto n = inputNames_.size();
    auto readScaler = [&](const char* key, std::vector<double>& values, bool positive) {
      const auto it = j.find(key);
      if (it == j.end() || !it->is_array() || it->size() != n) return false;
      for (const auto& item : *it) {
        if (!item.is_number()) return false;
        const double v = item.get<double>();
        if (!std::isfinite(v) || (positive && v <= 0.0)) return false;
        values.push_back(v);
      }
      return true;
    };
    if (!readScaler("input_mean", inputMean_, false) || !readScaler("input_std", inputStd_, true)) {
      note_ = where + "input_domain needs matching finite input_mean and positive input_std";
      return false;
    }
    for (double& scale : inputStd_) {
      if (scale < 1e-12) scale = 1.0;
    }
    loadInputDomain(&j, n);
    const auto& domain = j.at("input_domain");
    const auto nonnegative = [](const auto& value) {
      return value.is_number() && value >= 0.0;
    };
    bool radiusValid = false;
    if (domainMeasured_) {
      const auto& radius = domain.at("standardized_radius");
      radiusValid = radius.is_array() ? std::all_of(radius.begin(), radius.end(), nonnegative)
                                     : nonnegative(radius);
    }
    bool boundsValid = true;
    if (domain.contains("input_min") || domain.contains("input_max")) {
      boundsValid = inputMin_.size() == n && inputMax_.size() == n &&
          std::equal(inputMin_.begin(), inputMin_.end(), inputMax_.begin(),
                     [](double lo, double hi) { return lo <= hi; });
    }
    if (!radiusValid || !boundsValid || (domain.contains("joint") && !hasJointDomain()) ||
        (domain.contains("occupancy") && !hasOccupancy())) {
      note_ = where + "invalid measured input_domain";
      return false;
    }
  }
  if (!loadRoutingDomain(&j)) return false;
  loadTrainingProvenance(&j);
  ioSidecarSha256_ = trech::sha256Hex(bytes);
  return true;
} catch (const nlohmann::json::exception& e) {
  note_ = std::string("TorchScript IO sidecar: ") + e.what();
  return false;
}

bool GenericSurrogate::load(const std::string& path) {
  const bool ok = loadImpl(path);
  if (trace::active()) {
    mltrace::modelLoaded("generic_surrogate", path,
                         module_ ? "torchscript" : (valid_ ? networkKind() : "none"), ok, note_,
                         module_ ? mltrace::describe(*module_)
                                 : nlohmann::json{{"inputs", inputNames_}, {"outputs", outputNames_}});
  }
  return ok;
}

bool GenericSurrogate::loadImpl(const std::string& path) {
  modelPath_ = path;
  modelId_.clear();
  contentId_.clear();
  contentSha256_.clear();
  contentSizeBytes_ = 0;
  ioSidecarSha256_.clear();
  note_.clear();
  inputNames_.clear();
  outputNames_.clear();
  inputUnits_.clear();
  outputUnits_.clear();
  inputMean_.clear();
  inputStd_.clear();
  outputMean_.clear();
  outputStd_.clear();
  outputTransforms_.clear();
  inputDomainRadius_.clear();
  domainMeasured_ = false;
  routingDomain_ = RoutingDomain{};
  inputMin_.clear();
  inputMax_.clear();
  occupancyCounts_.clear();
  occupancyBins_ = 0;
  jointCenters_.clear();
  jointCenterCount_ = 0;
  jointRadius_ = 0.0;
  trainedScaleBands_.clear();
  hasHoldout_ = false;
  holdoutR2Min_ = 0.0;
  holdoutSamples_ = 0;
  outputAccuracy_.clear();
  hasOutputAccuracy_ = false;
  layers_.clear();
  hasBasis_ = false;
  basisNetworkInputs_.clear();
  basisChannelMean_.clear();
  basisChannelStd_.clear();
  basisOutputs_.clear();
  basisTermInput_.clear();
  networkKind_ = NetworkKind::kDense;
  set_ = SetNetwork{};
  groupLift_ = GroupLift{};
  valid_ = false;
  module_.reset();
  torchInputCount_ = 0;
  if (modelPath_.empty()) {
    note_ = "empty modelPath";
    return false;
  }
  // Read once: hashing a reopened path could describe a replacement artifact
  // rather than the bytes from which this model's weights were loaded.
  std::ifstream in(modelPath_, std::ios::binary);
  if (!in) {
    note_ = "cannot open model: " + modelPath_;
    return false;
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
  if (in.bad()) {
    note_ = "cannot read model: " + modelPath_;
    return false;
  }
  if (endsWith(modelPath_, ".json")) {
    if (!loadJson(bytes)) return false;
    contentId_ = "fnv1a64:" + trech::fnv1a64Hex(bytes);
    contentSha256_ = trech::sha256Hex(bytes);
    contentSizeBytes_ = bytes.size();
    return true;
  }
  try {
    std::istringstream stream(bytes, std::ios::in | std::ios::binary);
    module_ = std::make_unique<torch::jit::Module>(torch::jit::load(stream));
    module_->eval();
  } catch (const std::exception&) {
    module_.reset();
    note_ = "torch::jit::load failed";
    return false;
  }
  const std::string sha256 = trech::sha256Hex(bytes);
  if (!loadTorchIoSidecar(sha256)) {
    // Never fall back to positional-only: the declared names were wrong or
    // stale, and the caller asked for them by providing the sidecar.
    module_.reset();
    inputNames_.clear();
    outputNames_.clear();
    inputMean_.clear();
    inputStd_.clear();
    loadInputDomain(nullptr, 0);
    routingDomain_ = RoutingDomain{};
    inputUnits_.clear();
    outputUnits_.clear();
    trainedScaleBands_.clear();
    hasHoldout_ = false;
    outputAccuracy_.clear();
    hasOutputAccuracy_ = false;
    return false;
  }
  contentId_ = "fnv1a64:" + trech::fnv1a64Hex(bytes);
  contentSha256_ = sha256;
  contentSizeBytes_ = bytes.size();
  note_ = inputNames_.empty()
      ? "torchscript model loaded (positional; use predictVector)"
      : "torchscript model loaded with named IO from its .io.json sidecar";
  return true;
}

bool GenericSurrogate::loaded() const {
  if (valid_) {
    return true;
  }
  return static_cast<bool>(module_);
}

double GenericSurrogate::activate(Activation activation, double sum) {
  switch (activation) {
    case Activation::kRelu:
      return sum > 0.0 ? sum : 0.0;
    case Activation::kSilu:
      return sum / (1.0 + std::exp(-sum));
    case Activation::kTanh:
      return std::tanh(sum);
    case Activation::kSigmoid:
      return 1.0 / (1.0 + std::exp(-sum));
    case Activation::kNone:
      break;
  }
  return sum;
}

void GenericSurrogate::evalLayer(const Layer& layer, const double* in,
                                 double* out) {
  // Every neuron accumulates bias first, then input 0, 1, 2, ... -- the
  // same term order as a per-neuron dot product, so the result is
  // bit-identical while the inner loop stays vectorisable.
  for (std::size_t o = 0; o < layer.rows; ++o) {
    out[o] = layer.bias[o];
  }
  const double* weights = layer.weights.data();
  for (std::size_t i = 0; i < layer.cols; ++i) {
    const double activation = in[i];
    const double* column = weights + i * layer.rows;
    for (std::size_t o = 0; o < layer.rows; ++o) {
      // Explicit single-rounding fused multiply-add: naming the fusion
      // fixes the rounding of every accumulation step instead of leaving
      // it to whether an optimiser chose to contract `a += b * c`.
      out[o] = std::fma(column[o], activation, out[o]);
    }
  }
  for (std::size_t o = 0; o < layer.rows; ++o) {
    out[o] = activate(layer.activation, out[o]);
  }
}

std::vector<double>& GenericSurrogate::runDense(const std::vector<Layer>& layers,
                                                const double* in,
                                                std::vector<double>& x,
                                                std::vector<double>& y) {
  const double* current = in;
  std::vector<double>* target = &x;
  for (const Layer& layer : layers) {
    target->resize(layer.rows);
    evalLayer(layer, current, target->data());
    current = target->data();
    target = target == &x ? &y : &x;
  }
  // `target` now points at the buffer NOT written last.
  return target == &x ? y : x;
}

std::vector<double>* GenericSurrogate::predictSet(const double* z,
                                                  const double* raw,
                                                  Workspace& w) const {
  const SetNetwork& s = set_;
  const std::size_t E = s.elements, F = s.features, H = s.hidden;
  // Presence from the RAW mask feature (> 0.5), never from standardised units.
  auto present = [&](std::size_t e) {
    return !s.hasMask || raw[e * F + s.maskFeature] > 0.5;
  };
  w.state.resize(E * H);
  for (std::size_t e = 0; e < E; ++e) {
    const auto& h = runDense(s.phi, z + e * F, w.scratchA, w.scratchB);
    std::copy(h.begin(), h.begin() + static_cast<std::ptrdiff_t>(H),
              w.state.begin() + static_cast<std::ptrdiff_t>(e * H));
  }
  if (networkKind_ == NetworkKind::kMpnn) {
    const std::size_t R = s.relative.size();
    for (int round = 0; round < s.rounds; ++round) {
      w.nextState.assign(w.state.begin(), w.state.end());
      for (std::size_t i = 0; i < E; ++i) {
        if (!present(i)) continue;  // absent elements neither send nor pool
        w.aggregate.assign(H, 0.0);
        std::size_t neighbours = 0;
        for (std::size_t j = 0; j < E; ++j) {
          if (j == i || !present(j)) continue;
          w.b.resize(2 * H + R);
          std::copy(w.state.begin() + static_cast<std::ptrdiff_t>(i * H),
                    w.state.begin() + static_cast<std::ptrdiff_t>((i + 1) * H), w.b.begin());
          std::copy(w.state.begin() + static_cast<std::ptrdiff_t>(j * H),
                    w.state.begin() + static_cast<std::ptrdiff_t>((j + 1) * H),
                    w.b.begin() + static_cast<std::ptrdiff_t>(H));
          for (std::size_t r = 0; r < R; ++r) {
            const std::size_t k = s.relative[r];
            w.b[2 * H + r] = z[j * F + k] - z[i * F + k];
          }
          const auto& m = runDense(s.message, w.b.data(), w.scratchA, w.scratchB);
          for (std::size_t h = 0; h < H; ++h) w.aggregate[h] += m[h];
          ++neighbours;
        }
        if (s.meanAggregate && neighbours > 0) {
          for (double& v : w.aggregate) v /= static_cast<double>(neighbours);
        }
        w.b.resize(2 * H);
        std::copy(w.state.begin() + static_cast<std::ptrdiff_t>(i * H),
                  w.state.begin() + static_cast<std::ptrdiff_t>((i + 1) * H), w.b.begin());
        std::copy(w.aggregate.begin(), w.aggregate.end(),
                  w.b.begin() + static_cast<std::ptrdiff_t>(H));
        const auto& u = runDense(s.update, w.b.data(), w.scratchA, w.scratchB);
        std::copy(u.begin(), u.begin() + static_cast<std::ptrdiff_t>(H),
                  w.nextState.begin() + static_cast<std::ptrdiff_t>(i * H));
      }
      std::swap(w.state, w.nextState);
    }
  }
  // Pool present element states in ascending element order, then append the
  // standardised context inputs: the readout's input.
  w.b.assign(H + s.context, 0.0);
  std::size_t count = 0;
  for (std::size_t e = 0; e < E; ++e) {
    if (!present(e)) continue;
    const double* h = w.state.data() + e * H;
    for (std::size_t k = 0; k < H; ++k) {
      if (s.pool == Pool::kMax) {
        w.b[k] = count == 0 ? h[k] : std::max(w.b[k], h[k]);
      } else {
        w.b[k] += h[k];
      }
    }
    ++count;
  }
  if (s.pool == Pool::kMean && count > 0) {
    for (std::size_t k = 0; k < H; ++k) w.b[k] /= static_cast<double>(count);
  }
  for (std::size_t c = 0; c < s.context; ++c) w.b[H + c] = z[E * F + c];
  return &runDense(s.rho, w.b.data(), w.scratchA, w.scratchB);
}

bool GenericSurrogate::predictTorchVector(const double* inputs,
                                          std::size_t inputCount,
                                          std::vector<double>* out) const {
  const bool ok = predictTorchVectorImpl(inputs, inputCount, out);
  if (trace::active()) {
    mltrace::forward("generic_surrogate", modelPath_, "torchscript",
                     std::vector<double>(inputs, inputs + inputCount),
                     ok && out ? *out : std::vector<double>(), ok);
  }
  return ok;
}

bool GenericSurrogate::predictTorchVectorImpl(const double* inputs,
                                          std::size_t inputCount,
                                          std::vector<double>* out) const {
  if (!module_) return false;
  std::vector<float> features;
  features.reserve(inputCount);
  for (std::size_t i = 0; i < inputCount; ++i) {
    const auto value = static_cast<float>(inputs[i]);
    if (!std::isfinite(inputs[i]) || !std::isfinite(value)) return false;
    features.push_back(value);
  }
  torch::NoGradGuard noGrad;
  try {
    auto input = torch::from_blob(features.data(),
        {1, static_cast<long>(features.size())}, torch::kFloat32).clone();
    const auto output = module_->forward({input});
    if (!output.isTensor()) return false;
    const auto tensor = output.toTensor().to(torch::kCPU).to(torch::kFloat32).flatten().contiguous();
    const auto values = tensor.accessor<float, 1>();
    std::vector<double> decoded(static_cast<std::size_t>(tensor.numel()));
    for (std::size_t i = 0; i < decoded.size(); ++i) {
      if (!std::isfinite(values[i])) return false;
      decoded[i] = static_cast<double>(values[i]);
    }
    // Publish only after the complete tensor passed validation. Both public
    // positional APIs use this path, including conversion/error handling.
    *out = std::move(decoded);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

bool GenericSurrogate::predictBasis(const double* inputs, double* out,
                                    Workspace& workspace) const {
  const std::size_t nNet = basisNetworkInputs_.size();
  std::vector<double>& key = workspace.a;
  key.resize(nNet);
  for (std::size_t k = 0; k < nNet; ++k) {
    const std::size_t i = basisNetworkInputs_[k];
    key[k] = (inputs[i] - inputMean_[i]) / inputStd_[i];
  }
  // Per-element calls usually share their network inputs (the context), so the
  // coefficients are reused when the standardized inputs match bit for bit:
  // the same doubles a recomputation would give, at no network cost.
  const bool hit = workspace.basisOwner == this && workspace.basisSerial == loadSerial_ &&
                   workspace.basisKey.size() == nNet &&
                   std::memcmp(workspace.basisKey.data(), key.data(), nNet * sizeof(double)) == 0;
  if (!hit) {
    std::vector<double>* current = &workspace.a;
    std::vector<double>* next = &workspace.b;
    workspace.basisKey.assign(key.begin(), key.end());
    for (const Layer& layer : layers_) {
      next->resize(layer.rows);
      evalLayer(layer, current->data(), next->data());
      std::swap(current, next);
    }
    workspace.basisCoefficients.resize(current->size());
    for (std::size_t c = 0; c < current->size(); ++c) {
      workspace.basisCoefficients[c] =
          std::fma((*current)[c], basisChannelStd_[c], basisChannelMean_[c]);
    }
    workspace.basisOwner = this;
    workspace.basisSerial = loadSerial_;
  }
  const std::vector<double>& coefficients = workspace.basisCoefficients;
  // Decode every output before publishing any.
  std::vector<double>& decoded = workspace.b;
  decoded.resize(basisOutputs_.size());
  for (std::size_t o = 0; o < basisOutputs_.size(); ++o) {
    const BasisOutput& head = basisOutputs_[o];
    double value = 0.0;
    std::size_t channel = head.firstChannel;
    for (const std::size_t term : head.terms) {
      value = std::fma(coefficients[channel], inputs[term], value);
      ++channel;
    }
    if (head.bias) value += coefficients[channel];
    if (!std::isfinite(value)) return false;
    decoded[o] = value;
  }
  std::copy(decoded.begin(), decoded.end(), out);
  if (trace::active()) {
    mltrace::forward("generic_surrogate", modelPath_, networkKind(),
                     std::vector<double>(inputs, inputs + inputNames_.size()),
                     std::vector<double>(out, out + basisOutputs_.size()), true);
  }
  return true;
}

bool GenericSurrogate::predictInto(const double* inputs,
                                   std::size_t inputCount, double* out,
                                   std::size_t outCount,
                                   Workspace& workspace) const {
  if (!inputs || !out) {
    return false;
  }
  // A malformed geometry/context must not publish NaN charges, energies or
  // partially updated operator state. This applies to every backend and link.
  for (std::size_t i = 0; i < inputCount; ++i) {
    if (!std::isfinite(inputs[i])) return false;
  }
  if (valid_) {
    if (inputCount != inputNames_.size() || outCount != outputNames_.size()) {
      return false;
    }
    // Ping-pong between the two workspace buffers: after the first call each
    // resize() is a no-op, so a per-step operator over N elements performs
    // zero allocations.  Every element read below is written first.
    if (hasBasis_) return predictBasis(inputs, out, workspace);
    std::vector<double>* current = &workspace.a;
    std::vector<double>* next = &workspace.b;
    current->resize(inputCount);
    for (std::size_t i = 0; i < inputCount; ++i) {
      (*current)[i] = (inputs[i] - inputMean_[i]) / inputStd_[i];
    }
    if (networkKind_ != NetworkKind::kDense) {
      current = predictSet(workspace.a.data(), inputs, workspace);
    } else {
      for (const Layer& layer : layers_) {
        next->resize(layer.rows);
        evalLayer(layer, current->data(), next->data());
        std::swap(current, next);
      }
    }
    for (std::size_t o = 0; o < outCount; ++o) {
      // Destandardise with an explicit single-rounding fused multiply-add.
      // Written as `a * std + mean` this is exactly the expression a compiler
      // is free to contract or not; naming the fusion makes the result the
      // same on every compiler instead of an optimiser setting.
      double value = std::fma((*current)[o], outputStd_[o], outputMean_[o]);
      // Check the encoded value first: sigmoid must not conceal an overflowing
      // network/scaler as a seemingly valid saturated probability.
      if (!std::isfinite(value)) return false;
      const auto transform = o < outputTransforms_.size()
          ? outputTransforms_[o] : OutputTransform::kIdentity;
      if (transform == OutputTransform::kExp) {
        value = std::exp(value);
      } else if (transform == OutputTransform::kSigmoid) {
        // Each exponential has a non-positive argument, including extreme
        // finite logits. Saturation at 0/1 is valid; arithmetic overflow is not.
        // Trech.Methods.OutputLink: both branches equal the logistic function
        // (stableSigmoid_eq), in (0, 1) over the reals, and decoding the trainer's
        // logit encoding returns the label (sigmoid_logit_roundtrip).
        const double decay = std::exp(-std::abs(value));
        value = value >= 0.0 ? 1.0 / (1.0 + decay) : decay / (1.0 + decay);
      }
      if (!std::isfinite(value)) return false;
      (*current)[o] = value;
    }
    // Decode every output before publishing any: an overflowing link must not
    // leave a partially written state update in the caller's buffer.
    std::copy(current->begin(), current->end(), out);
    if (trace::active()) {
      mltrace::forward("generic_surrogate", modelPath_, networkKind(),
                       std::vector<double>(inputs, inputs + inputCount),
                       std::vector<double>(out, out + outCount), true);
    }
    return true;
  }
  std::vector<double> decoded;
  if (!outputNames_.empty() &&
      (inputCount != inputNames_.size() || outCount != outputNames_.size())) {
    return false;  // a named module serves exactly its declared layout
  }
  if (!predictTorchVector(inputs, inputCount, &decoded) || decoded.size() != outCount) {
    return false;  // caller sized `out` from a different output width
  }
  std::copy(decoded.begin(), decoded.end(), out);
  return true;
}

bool GenericSurrogate::predictVector(const std::vector<double>& inputs,
                                     std::vector<double>* out) const {
  if (!out) {
    return false;
  }
  if (valid_) {
    // One arithmetic implementation: the convenience form allocates its own
    // scratch and delegates, so it can never drift from the batched path.
    Workspace workspace;
    out->resize(outputNames_.size());
    if (!predictInto(inputs.data(), inputs.size(), out->data(), out->size(),
                     workspace)) {
      out->clear();
      return false;
    }
    return true;
  }
  // A positional-only TorchScript module carries no declared output width, so
  // the vector form sizes itself from the returned tensor. With a sidecar the
  // declared layout is enforced on both sides before anything is published.
  if (!outputNames_.empty()) {
    std::vector<double> decoded;
    if (inputs.size() != inputNames_.size() ||
        !predictTorchVector(inputs.data(), inputs.size(), &decoded) ||
        decoded.size() != outputNames_.size()) {
      return false;
    }
    *out = std::move(decoded);
    return true;
  }
  return predictTorchVector(inputs.data(), inputs.size(), out);
}

bool GenericSurrogate::predict(
    const std::unordered_map<std::string, double>& inputs,
    std::unordered_map<std::string, double>* out) const {
  if (!out || !loaded() || inputNames_.empty() || outputNames_.empty()) {
    return false;  // named prediction needs declared names (JSON or sidecar)
  }
  std::vector<double> x(inputNames_.size(), 0.0);
  for (std::size_t i = 0; i < inputNames_.size(); ++i) {
    const auto it = inputs.find(inputNames_[i]);
    if (it == inputs.end()) return false;
    x[i] = it->second;
  }
  std::vector<double> y;
  if (!predictVector(x, &y) || y.size() != outputNames_.size()) {
    return false;
  }
  out->clear();
  for (std::size_t o = 0; o < outputNames_.size(); ++o) {
    (*out)[outputNames_[o]] = y[o];
  }
  return true;
}

GenericSurrogate::Coverage GenericSurrogate::coverage(
    const std::unordered_map<std::string, double>& inputs) const {
  // Build the declared positional layout and delegate. Standalone coverage
  // retains legacy zero-fill diagnostics; prediction rejects missing facts.
  std::vector<double> x(inputNames_.size(), 0.0);
  for (std::size_t i = 0; i < inputNames_.size(); ++i) {
    const auto it = inputs.find(inputNames_[i]);
    if (it != inputs.end()) {
      x[i] = it->second;
    }
  }
  return coverageVector(x);
}

// The bin numpy.histogram(range=(lo, hi), bins=n) counts x in, which is how
// training builds the occupancy histogram: the scaled index, then numpy's
// correction against the linspace edges i*((hi-lo)/n) + lo (last edge hi),
// because the scaled index alone can land one bin off within ~1 ulp of an edge.
// Without the correction a training value just below an edge read as the next
// bin up, which could be empty, so a training row was flagged starved.
// Trech.Methods.Domain (formal/Trech/Methods/Domain.lean): the corrected index
// is the unique bin whose edges contain x (correct_spec, bin_unique), so a
// training value always lands in a populated bin (training_value_not_starved).
int GenericSurrogate::occupancyBin(double x, double lo, double hi, int n) {
  const double step = (hi - lo) / n;
  const auto edge = [&](int k) {
    return k >= n ? hi : static_cast<double>(k) * step + lo;
  };
  int bin = static_cast<int>((x - lo) / (hi - lo) * n);
  if (bin >= n) bin = n - 1;  // x == hi: the last bin is closed
  if (bin < 0) bin = 0;
  if (bin > 0 && x < edge(bin)) {
    --bin;
  } else if (bin != n - 1 && x >= edge(bin + 1)) {
    ++bin;
  }
  return bin;
}

GenericSurrogate::Coverage GenericSurrogate::coverageVector(
    const std::vector<double>& inputs) const {
  Workspace workspace;
  return coverageVector(inputs, workspace);
}

GenericSurrogate::Coverage GenericSurrogate::coverageVector(
    const std::vector<double>& inputs, Workspace& workspace) const {
  Coverage cov;
  cov.domainMeasured = domainMeasured_;
  if (!valid_ && (!module_ || !domainMeasured_)) {
    // Older sidecars and positional modules have no measured reference.
    return cov;
  }
  const bool checkJoint = jointCenterCount_ > 0 && !inputNames_.empty();
  if (checkJoint) workspace.a.resize(inputNames_.size());
  for (std::size_t i = 0; i < inputNames_.size(); ++i) {
    const double x = (i < inputs.size()) ? inputs[i] : 0.0;  // missing -> 0
    // A basis term only multiplies a coefficient, so the response is exactly linear
    // in it at any value: it is not a coordinate of the region the network learned.
    // Its joint coordinate is 0, as the trainer writes it in the covering centres.
    if (hasBasis_ && basisTermInput_[i]) {
      if (checkJoint) workspace.a[i] = 0.0;
      if (!std::isfinite(x)) {
        cov.outOfDomainInputs.push_back(inputNames_[i]);
        cov.extrapolation = std::numeric_limits<double>::infinity();
        cov.maxStandardizedDeviation = std::numeric_limits<double>::infinity();
      }
      continue;
    }
    const double z = (x - inputMean_[i]) / inputStd_[i];  // std_ floored at load
    if (checkJoint) workspace.a[i] = z;
    if (!std::isfinite(x)) {
      // A non-finite input is out of domain by definition, infinitely far out: its
      // excess would otherwise be NaN, which never compares above the tolerance, so
      // it read as in domain (Trech.Methods.Domain, nonfinite_out_of_domain).
      cov.outOfDomainInputs.push_back(inputNames_[i]);
      cov.extrapolation = std::numeric_limits<double>::infinity();
      cov.maxStandardizedDeviation = std::numeric_limits<double>::infinity();
      continue;
    }
    const double absZ = std::abs(z);
    if (absZ > cov.maxStandardizedDeviation) {
      cov.maxStandardizedDeviation = absZ;
    }
    const double radius = (i < inputDomainRadius_.size())
                              ? inputDomainRadius_[i]
                              : kDefaultStandardizedDomainRadius;
    const double over = absZ - radius;
    if (over > 1e-9) {  // tolerance so float noise on a constant feature is safe
      cov.outOfDomainInputs.push_back(inputNames_[i]);
      if (over > cov.extrapolation) {
        cov.extrapolation = over;
      }
    }

    // Starved-region check: within the trained range but in an unpopulated bin
    // (a hole the model interpolated through). Only when an occupancy histogram
    // is carried; a genuinely out-of-range value is already out-of-domain above.
    if (occupancyBins_ > 0 && i < occupancyCounts_.size() &&
        i < inputMin_.size() && i < inputMax_.size()) {
      const double lo = inputMin_[i];
      const double hi = inputMax_[i];
      if (hi > lo && x >= lo && x <= hi) {
        const int bin = occupancyBin(x, lo, hi, occupancyBins_);
        if (bin < static_cast<int>(occupancyCounts_[i].size()) &&
            occupancyCounts_[i][bin] == 0) {
          cov.starvedInputs.push_back(inputNames_[i]);
        }
      }
    }
  }
  cov.inDomain = cov.outOfDomainInputs.empty();
  std::sort(cov.outOfDomainInputs.begin(), cov.outOfDomainInputs.end());
  std::sort(cov.starvedInputs.begin(), cov.starvedInputs.end());

  // Trech.Methods.Domain: inDomain holds exactly when every excess
  // |z_i| - radius_i is within the tolerance, and extrapolation is then 0;
  // otherwise it is the largest excess (extrap_eq_zero_iff, le_extrap).

  // Joint starvation: distance in standardized space to the nearest training
  // region the model carries.  This is the check the two per-feature ones
  // structurally cannot make -- a point inside every feature's range can still
  // sit in a hole between the clusters training actually covered.  Skipped
  // entirely (and reported unmeasured) for a model with no joint reference, so
  // it costs nothing for models that do not carry one.
  // Trech.Methods.Coverage (formal/Trech/Methods/Coverage.lean): the partial-sum
  // break gives the full scan's minimum (scanAll_min), so both the verdict and the
  // reported distance are exact, covered or starved (scanAll_covered). Until
  // 2026-11-30 the scan also stopped at the first covering centre, which kept the
  // verdict but overstated a covered input's distance (covered_distance_not_min);
  // measured on the committed models the exact scan costs 90-210 ns more per call.
  if (checkJoint) {
    const std::size_t nIn = inputNames_.size();
    // Tolerance so a training point sitting exactly on the covering radius is
    // not flagged by float noise.
    const double accept = jointRadius_ * (1.0 + 1e-9) + 1e-12;
    const double acceptSquared = accept * accept;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t c = 0; c < jointCenterCount_; ++c) {
      const double* center = jointCenters_.data() + c * nIn;
      double sum = 0.0;
      for (std::size_t i = 0; i < nIn; ++i) {
        const double d = workspace.a[i] - center[i];
        sum += d * d;
        if (sum >= best) {
          break;  // this center cannot win; stop before finishing the row
        }
      }
      if (sum < best) best = sum;
    }
    cov.jointMeasured = true;
    cov.jointRadius = jointRadius_;
    cov.jointDistance = std::sqrt(best);
    cov.jointStarved = !(best <= acceptSquared);
  }
  return cov;
}

}  // namespace trech::ml
