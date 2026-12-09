#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "trech/ml/DomainRouting.hpp"
#include "trech/ml/ScaleCascade.hpp"

namespace trech::ml {

class GenericSurrogate;

// One integer-state transition. Delta is aligned with
// DiscreteTransitionRequest::speciesNames. The engine applies it atomically:
// either every resulting count is non-negative or no count changes.
struct TransitionChannel {
  std::string name;
  std::vector<std::int64_t> delta;
};

// A caller-declared conserved quantity (atoms, charge, packet identity, ...).
// Coefficients are aligned with speciesNames. A channel is eligible only when
// dot(coefficients, channel.delta) == 0 for every declared invariant.
struct TransitionConservation {
  std::string name;
  std::vector<std::int64_t> coefficients;
};

struct TransitionStage {
  std::string name;
  DimensionScale scale = DimensionScale::kUnscaled;
  const GenericSurrogate* model = nullptr;
  // Material/species class this stage serves (kAnyElementKind = every element).
  // Lets one call run several chemistries at once: a still-solid batch cell and
  // an already-molten cell evaluate different learned hazards in the same pass.
  std::size_t elementKindIndex = kAnyElementKind;
};

struct TransitionStageTrace {
  std::string model;
  DimensionScale scale = DimensionScale::kUnscaled;
  bool ran = false;
  std::string elementKind;          // "" = every element
  std::size_t elementsMatched = 0;  // elements this stage actually evaluated
  // Missing inputs (including another material's unproduced intermediates)
  // block that element-stage without evaluating a model or drawing RNG.
  std::vector<std::string> missingInputs;
  std::vector<std::string> intermediateOutputs;
  std::vector<std::string> hazardOutputs;
  std::vector<std::string> unappliedHazardOutputs;

  bool domainMeasured = false;
  std::size_t elementsOutOfDomain = 0;
  std::size_t elementsStarved = 0;
  double maxExtrapolation = 0.0;
  double maxStandardizedDeviation = 0.0;
  std::vector<std::string> outOfDomainInputs;
  std::vector<std::string> starvedInputs;
  bool scaleMismatch = false;
  std::string trainedScale;
  bool hasHoldout = false;
  double holdoutR2 = 0.0;
  int holdoutSamples = 0;
  // Per-OUTPUT measured held-out accuracy of this stage's model (empty when
  // the model carries none): `holdoutR2` above is the model's worst output,
  // this is the split, with a measured 1-sigma residual per quantity.
  std::vector<NamedOutputAccuracy> outputAccuracy;
  // JOINT starvation aggregated over elements: in range on every axis yet far
  // from any training point (the multivariate check the per-feature ones
  // cannot make). `jointMeasured` false -> the model carries no joint
  // reference and the check was not performed.
  bool jointMeasured = false;
  std::size_t elementsJointStarved = 0;
  double maxJointDistance = 0.0;
};

struct TransitionChannelTrace {
  std::string name;
  bool valid = true;
  bool nonZero = true;
  std::vector<std::string> violatedConservation;
  std::size_t attempted = 0;
  std::size_t accepted = 0;
  std::size_t rejectedAvailability = 0;
};

// State and aux are element-major dense blocks, matching StateEvolution:
// state[e * speciesNames.size() + s], aux[e * auxNames.size() + a].
struct DiscreteTransitionRequest {
  std::vector<std::string> speciesNames;
  std::vector<std::string> auxNames;
  std::size_t elementCount = 0;
  std::vector<std::int64_t> state;
  std::vector<double> aux;
  std::unordered_map<std::string, double> shared;
  double dt = 0.0;
  std::vector<TransitionChannel> channels;
  std::vector<TransitionConservation> conservation;
  std::uint64_t seed = 0;
  // Optional per-element material kind, exactly as in EvolutionRequest:
  // `elementKindNames` is the vocabulary, `elementKindIndex[e]` indexes it.
  // Empty = one population, every stage runs on every element.
  std::vector<std::string> elementKindNames;
  std::vector<std::size_t> elementKindIndex;
  // Domain routing, exactly as in EvolutionRequest (DomainRouting.hpp).
  bool routeByDomain = false;
  // Optional, routing only: choose among overlapping hazard rivals
  // (RivalCandidates). Values are per-channel transition probabilities for the
  // step; the combination adds every rival's change to the base odds (no rival
  // of the set). Without a callback, or with choice -1, overlapping rivals keep
  // the pre-arbitration behaviour (the last rival to run sets each hazard
  // output). Draws happen after the choice, once per cell in cell order.
  std::function<void(std::vector<RivalCandidates>&)> arbitrateRivals;
};

struct DiscreteTransitionResult {
  bool ran = false;
  bool transitionSchemaValid = true;
  bool hazardSchemaValid = true;
  std::string hazardMode;  // "direct" | "weighted" | ""
  std::vector<std::int64_t> state;
  std::size_t elementsEvaluated = 0;
  int stagesRun = 0;
  int stagesExtrapolating = 0;
  int stagesScaleMismatched = 0;
  int stagesStarved = 0;
  std::size_t inferenceCount = 0;
  std::size_t outOfDomainInferenceCount = 0;
  // Successful evaluations with either density failure (counted once) or an
  // off-trained-band stage, independent of hull-domain failures.
  std::size_t starvedInferenceCount = 0;
  std::size_t scaleMismatchedInferenceCount = 0;
  std::size_t drawCount = 0;
  std::size_t transitionAttempts = 0;
  std::size_t transitionsAccepted = 0;
  std::size_t rejectedAvailability = 0;
  std::size_t hazardsClamped = 0;
  std::size_t weightsClamped = 0;
  std::size_t hazardRenormalizedElements = 0;
  std::vector<TransitionStageTrace> stages;
  DomainRouting routing;  // active only when the request asked for routing
  std::vector<TransitionChannelTrace> channelTrace;
  // Per element, the index of the channel that fired and was applied this step, or -1 when
  // the element drew no transition, its draw was rejected for availability, or it was not
  // drawn at all. At most one channel fires per element per step. Sized elementCount whenever
  // the topology is valid (empty otherwise).
  std::vector<int> elementChannels;
  // Per element and channel (element-major, elementCount x channels), the probability that the
  // channel fires this step, after clamping, renormalisation and rival arbitration: the odds
  // the draw used. 0 for an element whose chemistry was claimed but cannot draw; NaN for an
  // element no stage claimed (it is never drawn). Sized whenever the topology is valid.
  std::vector<double> channelProbabilities;
  // Overlapping rival candidates handed to arbitrateRivals (with the choices).
  std::vector<RivalCandidates> rivals;
};

// The engine's two-stage draw for one element, given one uniform `draw` in [0, 1): no
// transition (-1) when draw >= eventHazard, else the channel whose cumulative score interval
// holds (draw / eventHazard) * scoreSum (the last channel absorbs rounding at the top). Channel
// c fires with probability eventHazard * scores[c] / scoreSum (Lean pair, optional:
// Trech.Methods.Transition). Pure; it consumes no RNG itself.
long selectTransitionChannel(double draw, double eventHazard, const double* scores,
                             double scoreSum, std::size_t channelCount);

// Physics-agnostic learned discrete transition operator.
//
// Models may expose exactly one of two output conventions:
//   hazard_<channel>               direct competing per-channel hazards
//   hazard + weight_<channel>      one event hazard + relative channel weights
//
// Hazards and weights are clamped to [0,1]. Direct hazards whose sum exceeds 1
// are renormalized deterministically. One transition may occur per element per
// call. The model never edits counts directly: the engine owns seeded draws,
// non-negative availability, atomic application, and declared conservation.
class DiscreteTransition {
 public:
  void addStage(std::string name, DimensionScale scale,
                const GenericSurrogate* model,
                std::size_t elementKindIndex = kAnyElementKind);

  DiscreteTransitionResult react(
      const DiscreteTransitionRequest& request) const;

  static std::string channelHazardOutputName(const std::string& channel);
  static std::string channelWeightOutputName(const std::string& channel);

 private:
  std::vector<TransitionStage> stages_;
};

}  // namespace trech::ml
