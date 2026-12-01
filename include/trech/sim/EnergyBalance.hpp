#pragma once

// Energy balance of one recorded Geant4 step (a classic law with an optional Lean pair).
//
// A step that turns an incoming particle of kinetic energy E_pre into an outgoing one of
// kinetic energy E_post, secondaries of kinetic energies T_i and a local deposit d conserves
// energy when
//
//     E_pre + Q = E_post + sum_i T_i + d,
//
// where Q is the rest-mass energy released by the step (0 for Compton scattering,
// photo-absorption with local binding deposit, Rayleigh scattering and ionisation; -2 m_e c^2
// for a gamma conversion). The engine reads the residual from Geant4's own step record in
// SteppingAction. It only observes: it never changes transport, RNG, emits or scores other
// than the check's own record. It is evaluated on a primary photon's first Compton scatter when
// a `compton_energy_transfer` analytic check is configured, and on every recorded step of every
// generation when `analytic.stepEnergyBalance` is true (stepAccount below gives Q).
//
// Lean pair (optional, for validation): Trech.Laws.EnergyBalance in
// formal/Trech/Laws/EnergyBalance.lean states the balance, bounds each product by the
// incoming energy when Q = 0, and proves that balanced steps telescope along a track. A theorem
// over the reals does not certify this double-precision evaluation; the tolerance below is
// stated for doubles.

#include "trech/core/FormalLaws.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <string>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace trech {
namespace sim {
namespace energy_balance {

// Relative tolerance for a balanced step in doubles. Geant4 forms the electron energy as
// E_pre - E_post, so a balanced Compton step closes to a few ulp of E_pre.
constexpr double kRelativeTolerance = 1e-12;

// |(E_pre + Q) - (E_post + sum T_i + d)| divided by the largest term's magnitude, summed with
// Neumaier compensation so the check does not report its own rounding. Returns 0 for a step
// with no energy at all, and NaN when any input is not finite.
inline double relativeResidual(double preKineticEnergy, double restMassReleased,
                               double postKineticEnergy, const std::vector<double>& secondaryKineticEnergies,
                               double localDeposit) {
  std::vector<double> terms;
  terms.reserve(secondaryKineticEnergies.size() + 4);
  terms.push_back(preKineticEnergy);
  terms.push_back(restMassReleased);
  terms.push_back(-postKineticEnergy);
  for (const double t : secondaryKineticEnergies) terms.push_back(-t);
  terms.push_back(-localDeposit);
  double scale = 0.0;
  for (const double t : terms) {
    if (!std::isfinite(t)) return std::nan("");
    scale = std::max(scale, std::abs(t));
  }
  if (scale == 0.0) return 0.0;
  return std::abs(formal::compensatedSum(terms.data(), terms.size())) / scale;
}

// Momentum balance of the same step, the hypothesis `k = k' + p` of the Lean pair
// Trech.Laws.TwoBody (formal/Trech/Laws/TwoBody.lean), which derives the Compton relation from
// four-momentum conservation: |p_pre - p_post - sum p_i| over the largest momentum magnitude
// among the terms, per Cartesian component with Neumaier sums, the largest component reported.
// It holds only where every product is recorded as a track: a particle absorbed on the spot
// (an electron below the production threshold) carries momentum the step record drops, so
// callers check steps whose products are all tracks. NaN when any input is not finite.
using Momentum = std::array<double, 3>;

inline double relativeMomentumResidual(const Momentum& pre, const Momentum& post,
                                       const std::vector<Momentum>& secondaries) {
  double scale = 0.0;
  auto magnitude = [](const Momentum& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
  for (const Momentum* v : {&pre, &post}) scale = std::max(scale, magnitude(*v));
  for (const auto& v : secondaries) scale = std::max(scale, magnitude(v));
  double worst = 0.0;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    std::vector<double> terms = {pre[axis], -post[axis]};
    for (const auto& v : secondaries) terms.push_back(-v[axis]);
    for (const double t : terms) {
      if (!std::isfinite(t)) return std::nan("");
    }
    worst = std::max(worst, std::abs(formal::compensatedSum(terms.data(), terms.size())));
  }
  return scale == 0.0 ? 0.0 : worst / scale;
}

// Stated tolerance for relativeMomentumResidual on a scatter that hands kinetic energy T to a
// particle of mass m. Its momentum sqrt(T (T + 2m)) is formed from T = E - E', which carries a
// rounding error of a few ulp of E; for T << m that error grows by sqrt(m / 2T) relative to E
// (for a photon: 1 / (eps sqrt(2 (1 - cos theta)))). The bound is kRelativeTolerance plus eight
// times that rounding model; it says how far doubles can miss the real-valued Lean statement.
inline double momentumRoundingBound(double kineticEnergy, double mass) {
  if (!(kineticEnergy > 0.0) || !(mass > 0.0)) return kRelativeTolerance;
  return kRelativeTolerance +
         8.0 * std::numeric_limits<double>::epsilon() * std::sqrt(mass / (2.0 * kineticEnergy));
}

// ---- Rest-mass term of any step (analytic.stepEnergyBalance) ------------------------------
//
// One particle entering or leaving a step: rest mass and kinetic energy (MeV), its
// electron-flavour lepton number (e-, nu_e: +1; e+, anti-nu_e: -1), baryon number and charge in
// units of e (a Geant4 ion carries its bare nuclear charge and nuclear mass).
struct Body {
  double mass = 0.0;
  double kinetic = 0.0;
  int electronLepton = 0;
  int baryon = 0;
  int charge = 0;
};

// What the step's products are made from, beyond the incoming particle:
// - atomic electrons: electron-flavour lepton number is conserved, so every lepton the step
//   adds (a Compton or delta electron, the electron a positron annihilates with) came from an
//   atom: N_e = L_out - L_in. Binding energies are part of the deposit Geant4 records;
// - a target nucleus (hadronic steps; `targetA` > 0): its nuclear mass enters;
// - a residual nucleus: baryons and charge that entered but left as no recorded track (a recoil
//   below Geant4's tracking threshold, whose energy is in the deposit) are one nucleus of
//   A = B_in - B_out, Z = C_in - C_out, whose nuclear mass leaves.
// Q = M_in - M_out is the rest-mass energy the step released.
//
// The incoming particle: `survives` is false when a process removed it (absorbed, decayed,
// annihilated); a particle leaving the world survives the step. A removed particle carries no
// energy out, whatever post-step kinetic energy Geant4 left on the record (G4Decay leaves the
// pre-decay value). A particle that stops (post-step kinetic energy 0) and is removed without
// products that replace it (an electron slowed to rest by ionisation) stays in the medium at rest:
// when the products cannot account for it, it is counted as still present. A particle a process
// removes with kinetic energy and nothing else (a neutron killer, a user time cut) takes that
// energy out of the simulation: such a step is reported as `removed_with_kinetic_energy`, not
// graded. Any other step the bookkeeping cannot account for (fewer leptons out than in,
// negative residual numbers, an unknown nucleus) is reported with its reason, not graded.
struct StepAccount {
  bool accountable = false;
  bool stoppedInMedium = false;    // counted as still present at rest (see above)
  double restMassReleased = 0.0;   // Q (MeV)
  double relativeResidual = 0.0;   // relativeResidual(E_pre, Q, E_post, T_i, d)
  double absoluteResidual = 0.0;   // |E_pre + Q - E_post - sum T_i - d| (MeV)
  int atomicElectrons = 0;
  int residualA = 0;
  int residualZ = 0;
  std::string reason;
};

namespace detail {

inline StepAccount accountOnce(const Body& incoming, bool survives, double postKinetic,
                               const std::vector<Body>& secondaries, int targetA, int targetZ,
                               double deposit, double electronMass,
                               const std::function<double(int, int)>& nuclearMass) {
  StepAccount out;
  int leptonOut = survives ? incoming.electronLepton : 0;
  int baryonOut = survives ? incoming.baryon : 0;
  int chargeOut = survives ? incoming.charge : 0;
  std::vector<double> masses = {incoming.mass};
  if (survives) masses.push_back(-incoming.mass);
  std::vector<double> kinetic;
  kinetic.reserve(secondaries.size());
  for (const auto& body : secondaries) {
    leptonOut += body.electronLepton;
    baryonOut += body.baryon;
    chargeOut += body.charge;
    masses.push_back(-body.mass);
    kinetic.push_back(body.kinetic);
  }
  out.atomicElectrons = leptonOut - incoming.electronLepton;
  if (out.atomicElectrons < 0) {
    out.reason = "lepton_number";
    return out;
  }
  for (int i = 0; i < out.atomicElectrons; ++i) masses.push_back(electronMass);
  const int baryonIn = incoming.baryon + std::max(targetA, 0);
  const int chargeIn = incoming.charge + std::max(targetZ, 0) - out.atomicElectrons;
  if (targetA > 0) {
    const double target = nuclearMass(targetA, targetZ);
    if (!(target > 0.0)) {
      out.reason = "unknown_target_nucleus";
      return out;
    }
    masses.push_back(target);
  }
  out.residualA = baryonIn - baryonOut;
  out.residualZ = chargeIn - chargeOut;
  if (out.residualA < 0 || (out.residualA == 0 && out.residualZ != 0) || out.residualZ < 0 ||
      out.residualZ > out.residualA) {
    out.reason = "baryon_or_charge";
    return out;
  }
  if (out.residualA > 0) {
    const double residual = nuclearMass(out.residualA, out.residualZ);
    if (!(residual > 0.0)) {
      out.reason = "unknown_residual_nucleus";
      return out;
    }
    masses.push_back(-residual);
  }
  out.restMassReleased = formal::compensatedSum(masses.data(), masses.size());
  const double leaving = survives ? postKinetic : 0.0;
  out.relativeResidual = relativeResidual(incoming.kinetic, out.restMassReleased, leaving, kinetic, deposit);
  std::vector<double> terms = {incoming.kinetic, out.restMassReleased, -leaving, -deposit};
  for (const double t : kinetic) terms.push_back(-t);
  out.absoluteResidual = std::abs(formal::compensatedSum(terms.data(), terms.size()));
  out.accountable = std::isfinite(out.relativeResidual) && std::isfinite(out.absoluteResidual);
  if (!out.accountable) out.reason = "not_finite";
  return out;
}

}  // namespace detail

// `nuclearMass(A, Z)` returns the nuclear mass in MeV (Geant4: G4NucleiProperties), or a
// non-positive value when it does not know the nucleus.
inline StepAccount stepAccount(const Body& incoming, bool survives, double postKinetic,
                               const std::vector<Body>& secondaries, int targetA, int targetZ,
                               double deposit, double electronMass,
                               const std::function<double(int, int)>& nuclearMass) {
  if (!survives && secondaries.empty() && deposit == 0.0 && postKinetic > 0.0) {
    StepAccount out;
    out.reason = "removed_with_kinetic_energy";
    return out;
  }
  auto out = detail::accountOnce(incoming, survives, postKinetic, secondaries, targetA, targetZ, deposit,
                                 electronMass, nuclearMass);
  if (!out.accountable && !survives && postKinetic == 0.0 &&
      (out.reason == "lepton_number" || out.reason == "baryon_or_charge")) {
    auto stopped = detail::accountOnce(incoming, true, 0.0, secondaries, targetA, targetZ, deposit,
                                       electronMass, nuclearMass);
    if (stopped.accountable) {
      stopped.stoppedInMedium = true;
      return stopped;
    }
  }
  return out;
}

// Geant4's own promise for a hadronic final state (G4HadronicProcess::CheckResult): it re-samples
// an interaction only when |dE| exceeds BOTH the model's absolute level and its relative level
// times the projectile's kinetic energy. A hadronic step is graded by the same rule.
inline bool withinHadronicLevels(double absoluteResidual, double projectileKinetic, double relativeLevel,
                                 double absoluteLevel) {
  return absoluteResidual <= absoluteLevel || absoluteResidual <= relativeLevel * projectileKinetic;
}

}  // namespace energy_balance
}  // namespace sim
}  // namespace trech
