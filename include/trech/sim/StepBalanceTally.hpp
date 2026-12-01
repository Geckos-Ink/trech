#pragma once

// Per-process tally of the every-step energy balance (analytic.stepEnergyBalance): how many
// steps each defining process took, how many balanced within its tolerance, the largest
// relative residual, and the steps the balance could not account for, by reason
// (energy_balance::StepAccount). A G4VAccumulable so worker threads merge into the master.
// Observation only.

#include "G4VAccumulable.hh"

#include <algorithm>
#include <map>
#include <string>

namespace trech::sim {

class StepBalanceTally final : public G4VAccumulable {
public:
  struct Entry {
    bool hadronic = false;     // graded by Geant4's model levels, not the strict tolerance
    long long samples = 0;     // steps graded (accountable)
    long long violations = 0;  // graded steps outside their tolerance
    long long stoppedInMedium = 0;  // graded with the stopped particle counted at rest
    double maxRelativeResidual = 0.0;
    double maxAbsoluteResidualMeV = 0.0;
    double maxRestMassReleasedMeV = 0.0;  // largest |Q| seen
    std::map<std::string, long long> unaccounted;  // reason -> steps not graded
  };

  void add(const std::string& process, bool hadronic, bool accountable, bool violated,
           bool stoppedInMedium, double relative, double absolute, double restMass,
           const std::string& reason) {
    auto& entry = entries_[process];
    entry.hadronic = entry.hadronic || hadronic;
    if (!accountable) {
      ++entry.unaccounted[reason];
      return;
    }
    ++entry.samples;
    if (violated) ++entry.violations;
    if (stoppedInMedium) ++entry.stoppedInMedium;
    entry.maxRelativeResidual = std::max(entry.maxRelativeResidual, relative);
    entry.maxAbsoluteResidualMeV = std::max(entry.maxAbsoluteResidualMeV, absolute);
    entry.maxRestMassReleasedMeV = std::max(entry.maxRestMassReleasedMeV, restMass < 0 ? -restMass : restMass);
  }

  const std::map<std::string, Entry>& entries() const { return entries_; }

  void Merge(const G4VAccumulable& other) override {
    for (const auto& [process, worker] : static_cast<const StepBalanceTally&>(other).entries_) {
      auto& entry = entries_[process];
      entry.hadronic = entry.hadronic || worker.hadronic;
      entry.samples += worker.samples;
      entry.stoppedInMedium += worker.stoppedInMedium;
      entry.maxAbsoluteResidualMeV = std::max(entry.maxAbsoluteResidualMeV, worker.maxAbsoluteResidualMeV);
      entry.violations += worker.violations;
      entry.maxRelativeResidual = std::max(entry.maxRelativeResidual, worker.maxRelativeResidual);
      entry.maxRestMassReleasedMeV = std::max(entry.maxRestMassReleasedMeV, worker.maxRestMassReleasedMeV);
      for (const auto& [reason, n] : worker.unaccounted) entry.unaccounted[reason] += n;
    }
  }

  void Reset() override { entries_.clear(); }

private:
  std::map<std::string, Entry> entries_;
};

}  // namespace trech::sim
