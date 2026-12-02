#include "trech/sim/EventAction.hpp"
#include "trech/sim/Geant4Trace.hpp"
#include "trech/sim/EventRecords.hpp"
#include "trech/sim/RunAction.hpp"
#include "trech/core/SimulationBudget.hpp"
#include "trech/core/PrecisionTarget.hpp"

#include <cmath>

#include "G4Event.hh"
#include "G4RunManager.hh"
#if defined(G4MULTITHREADED)
#include "G4MTRunManager.hh"
#endif
#include "G4SafetyHelper.hh"
#include "G4Threading.hh"
#include "G4TransportationManager.hh"
#include "G4SystemOfUnits.hh"

#include <algorithm>
#include <limits>
#include <utility>

#include <nlohmann/json.hpp>

namespace trech {
namespace {

TrechRunAction* currentRunAction() {
  auto* manager = G4RunManager::GetRunManager();
  if (!manager) {
    return nullptr;
  }
  return const_cast<TrechRunAction*>(
      dynamic_cast<const TrechRunAction*>(manager->GetUserRunAction()));
}

} // namespace

TrechEventAction::TrechEventAction(const TrechConfig& cfg, const RunOptions& options,
                                   const std::shared_ptr<EventRecords>& records)
    : cfg_(cfg),
      options_(options),
      stratifier_(cfg_.stratify, cfg_.determinism, options.stratifierModelSnapshot),
      records_(records),
      eventEdep_(0.0),
      totalStepCount_(0),
      totalTrackCount_(0),
      totalTrackLength_(0.0),
      opticalPhotonSteps_(0),
      opticalPhotonTracks_(0),
      opticalPhotonTrackLength_(0.0),
      eventPrimaryCount_(0) {}

void TrechEventAction::BeginOfEventAction(const G4Event* event) {
  // The safety helper caches the distance at a position across tracks/events.
  // At a repeated source position this can make the MSC branch depend on the
  // previous event assigned to this worker, despite per-event RNG seeding.
  // Reset only strict MT workers; preserve the established serial trajectory.
#if defined(G4MULTITHREADED)
  const auto* master = G4MTRunManager::GetMasterRunManager();
  if (cfg_.determinism.mode == "strict" && G4Threading::IsWorkerThread() &&
      master && master->GetNumberOfThreads() > 1) {
    G4TransportationManager::GetTransportationManager()->GetSafetyHelper()->InitialiseHelper();
  }
#endif
  if (auto* runAction = currentRunAction()) {
    runAction->RecordHookOnEventStart();
    if (cfg_.hooks.registered.size() > 0 && event) {
      runAction->DispatchHook("onEventStart", event->GetEventID());
    }
    if (event) {
      const int nVertex = event->GetNumberOfPrimaryVertex();
      int primaryCount = 0;
      for (int i = 0; i < nVertex; ++i) {
        if (auto* vertex = event->GetPrimaryVertex(i)) {
          primaryCount += vertex->GetNumberOfParticle();
        }
      }
      if (primaryCount <= 0) {
        primaryCount = 1;  // particle gun fallback
      }
      eventPrimaryCount_ = primaryCount;
      transmittedAtEventStart_ = runAction->PrimariesTransmittedLocal();
      uncollidedAtEventStart_ = runAction->PrimariesUncollidedLocal();
      for (int i = 0; i < primaryCount; ++i) {
        runAction->AddPrimaryEmitted();
      }
    }
  }
  ResetEvent();
  sim::g4trace::eventStarted(event);
}

void TrechEventAction::EndOfEventAction(const G4Event* event) {
  sim::g4trace::eventEnded(event, eventEdep_ / MeV, static_cast<double>(totalStepCount_),
                           static_cast<double>(totalTrackCount_));
  const auto totalEdepMeV = eventEdep_ / MeV;
  const auto photonTrackLengthMm = opticalPhotonTrackLength_ / mm;
  const auto totalTrackLengthMm = totalTrackLength_ / mm;
  const ml::EventFeatures features = {
    totalEdepMeV,
    totalTrackLengthMm,
    totalStepCount_,
    totalTrackCount_,
    opticalPhotonSteps_,
    opticalPhotonTracks_,
    photonTrackLengthMm,
  };

  // Trust evidence from THIS event's onEventEnd hook only. Earlier callbacks
  // and other events must not leak into the event's resim decision.
  HookInferenceCounts inference;
  if (event) {
    if (auto* runAction = currentRunAction()) {
      runAction->RecordHookOnEventEnd();
      runAction->RecordEventSummary(eventEdep_);
      runAction->RecordEventMultiplicity(
          static_cast<double>(std::max(0, totalTrackCount_ - eventPrimaryCount_)),
          totalTrackLengthMm);
      runAction->RecordEventSecondarySpecies(secondarySpeciesCounts_);
      std::array<double, sim::secondary_species::kCount> edepMeV{};
      std::array<double, sim::secondary_species::kCount> lengthMm{};
      for (std::size_t k = 0; k < edepMeV.size(); ++k) {
        edepMeV[k] = edepByClass_[k] / MeV;
        lengthMm[k] = trackLengthByClass_[k] / mm;
      }
      runAction->RecordEventClassSplit(edepMeV, lengthMm);
      runAction->RecordEventFeatureVector(features);
      inference = runAction->DispatchHook("onEventEnd",
                              event->GetEventID(),
                              -1,
                              0.0,
                              0.0,
                              totalEdepMeV,
                              totalTrackLengthMm,
                              totalStepCount_,
                              totalTrackCount_,
                              opticalPhotonSteps_,
                              opticalPhotonTracks_,
                              photonTrackLengthMm);
    }
  }
  // Both stops are soft: the finished event is kept and no further event starts. The precision
  // target sees the same per-event deposit as the run's event moments.
  // A volume target watches that scored volume's deposit in the event just closed.
  bool precise = false;
  if (event && options_.precisionTarget) {
    auto& target = *options_.precisionTarget;
    double tally = totalEdepMeV;
    if (target.volumeHitFraction()) {
      // A Bernoulli tally: did this event deposit anything in the scored volume?
      auto* runAction = currentRunAction();
      const double deposit = runAction ? runAction->ClosedEventVolumeEdepMeV(target.volume())
                                       : std::numeric_limits<double>::quiet_NaN();
      tally = std::isnan(deposit) ? deposit : (deposit > 0.0 ? 1.0 : 0.0);
    } else if (target.fractionTally()) {
      auto* runAction = currentRunAction();
      const long long counted =
          !runAction ? 0
          : target.uncollidedFraction() ? runAction->PrimariesUncollidedLocal() - uncollidedAtEventStart_
                                        : runAction->PrimariesTransmittedLocal() - transmittedAtEventStart_;
      tally = runAction && eventPrimaryCount_ > 0
                  ? static_cast<double>(counted) / static_cast<double>(eventPrimaryCount_)
                  : std::numeric_limits<double>::quiet_NaN();
    } else if (!target.volume().empty()) {
      auto* runAction = currentRunAction();
      tally = runAction ? runAction->ClosedEventVolumeEdepMeV(target.volume())
                        : std::numeric_limits<double>::quiet_NaN();
    }
    precise = target.observe(tally);
  }
  const bool outOfTime = event && options_.simulationBudget && options_.simulationBudget->finishEvent();
  if (precise || outOfTime) {
    G4RunManager::GetRunManager()->AbortRun(true);
  }
  if (!cfg_.stratify.enable) {
    return;
  }
  if (!event) {
    return;
  }

  const auto result = stratifier_.Evaluate(features);
  // Each policy is explicit: sparse training and off-band use are independent
  // evidence, and must never become hull-domain failures in the OOD counter.
  const bool extendedPolicy =
      cfg_.stratify.resimOnStarvation || cfg_.stratify.resimOnScaleMismatch;
  auto inferenceReasons = nlohmann::json::array();
  if (cfg_.stratify.resimOnLowConfidence && inference.outOfDomain > 0) {
    inferenceReasons.push_back("inference_out_of_domain");
  }
  if (cfg_.stratify.resimOnStarvation && inference.starved > 0) {
    inferenceReasons.push_back("inference_starved");
  }
  if (cfg_.stratify.resimOnScaleMismatch && inference.scaleMismatched > 0) {
    inferenceReasons.push_back("inference_scale_mismatch");
  }
  const bool lowConfidence = !inferenceReasons.empty();
  auto appendTrustEvidence = [&](nlohmann::json& target) {
    target["low_confidence_inference"] = lowConfidence;
    target["inference_out_of_domain_count"] = inference.outOfDomain;
    // Preserve legacy event/queue bytes when neither new policy is requested.
    if (extendedPolicy) {
      target["inference_starved_count"] = inference.starved;
      target["inference_scale_mismatch_count"] = inference.scaleMismatched;
      target["inference_resim_reasons"] = inferenceReasons;
    }
  };

  nlohmann::json record;
  record["phase"] = "event_end";
  record["event_id"] = event->GetEventID();
  record["total_edep_mev"] = totalEdepMeV;
  record["total_track_length_mm"] = totalTrackLengthMm;
  record["total_step_count"] = totalStepCount_;
  record["total_track_count"] = totalTrackCount_;
  record["optical_photon_tracks"] = opticalPhotonTracks_;
  record["optical_photon_steps"] = opticalPhotonSteps_;
  record["optical_photon_track_length_mm"] = photonTrackLengthMm;
  record["optics_enabled"] = cfg_.optics.enable;
  record["stratification"] = {
    {"enabled", cfg_.stratify.enable},
    {"label", result.label},
    {"reason", result.reason},
    {"source", result.source},
    {"exceptional", result.exceptional},
  };
  appendTrustEvidence(record["stratification"]);

  EventRecords::Lines lines;
  lines.scores = record.dump();

  if (cfg_.stratify.dumpFeatures) {
    nlohmann::json featuresRecord;
    featuresRecord["phase"] = "event_features";
    featuresRecord["event_id"] = event->GetEventID();
    featuresRecord["features"] = {
      {"total_edep_mev", totalEdepMeV},
      {"total_track_length_mm", totalTrackLengthMm},
      {"total_step_count", totalStepCount_},
      {"total_track_count", totalTrackCount_},
      {"optical_photon_steps", opticalPhotonSteps_},
      {"optical_photon_tracks", opticalPhotonTracks_},
      {"optical_photon_track_length_mm", photonTrackLengthMm},
    };
    featuresRecord["label"] = result.label;
    featuresRecord["exceptional"] = result.exceptional;
    featuresRecord["source"] = result.source;
    lines.features = featuresRecord.dump();
  }

  if (cfg_.stratify.dumpResimQueue && (result.exceptional || lowConfidence)) {
    nlohmann::json resimRecord;
    resimRecord["phase"] = "resim_candidate";
    resimRecord["event_id"] = event->GetEventID();
    resimRecord["label"] = result.label;
    // Preserve feature-classification precedence and retain every enabled
    // inference cause in inference_resim_reasons when using the new policies.
    resimRecord["reason"] =
        result.exceptional ? result.reason : inferenceReasons.front().get<std::string>();
    resimRecord["source"] =
        result.exceptional ? result.source : "cascade_coverage";
    appendTrustEvidence(resimRecord);
    lines.resimCandidate = resimRecord.dump();
  }
  records_->submit(event->GetEventID(), std::move(lines));

  if (auto* runAction = currentRunAction()) {
    runAction->AddStratifyResult(result);
    if (lowConfidence) {
      runAction->AddLowConfidenceEvent();
    }
  }
}

namespace {
// Unknown or negative classes fall into "other", matching secondary_species::name.
std::size_t classSlot(int species) {
  constexpr auto other = static_cast<std::size_t>(sim::secondary_species::kOther);
  return species < 0 ? other : std::min(static_cast<std::size_t>(species), other);
}
} // namespace

void TrechEventAction::AddEnergyDeposit(double edep, int stepSpecies) {
  eventEdep_ += edep;
  edepByClass_[classSlot(stepSpecies)] += edep;
}

void TrechEventAction::AddStep(double stepLength, int stepSpecies) {
  totalStepCount_ += 1;
  totalTrackLength_ += stepLength;
  trackLengthByClass_[classSlot(stepSpecies)] += stepLength;
}

void TrechEventAction::AddTrack() {
  totalTrackCount_ += 1;
}

void TrechEventAction::AddOpticalPhotonStep(double stepLength) {
  opticalPhotonSteps_ += 1;
  opticalPhotonTrackLength_ += stepLength;
}

void TrechEventAction::AddOpticalPhotonTrack() {
  opticalPhotonTracks_ += 1;
}

void TrechEventAction::AddSecondaryTrack(sim::secondary_species::Species species) {
  if (species < secondarySpeciesCounts_.size()) {
    secondarySpeciesCounts_[species] += 1;
  }
}

void TrechEventAction::ResetEvent() {
  secondarySpeciesCounts_.fill(0);
  edepByClass_.fill(0.0);
  trackLengthByClass_.fill(0.0);
  eventEdep_ = 0.0;
  totalStepCount_ = 0;
  totalTrackCount_ = 0;
  totalTrackLength_ = 0.0;
  opticalPhotonSteps_ = 0;
  opticalPhotonTracks_ = 0;
  opticalPhotonTrackLength_ = 0.0;
}

} // namespace trech
