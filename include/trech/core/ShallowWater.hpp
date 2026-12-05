#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace trech::lattice {

// Shallow-water lattice Boltzmann (D2Q9, Zhou 2004, "Lattice Boltzmann Methods for Shallow Water
// Flows"): a free-surface method. Each node carries the depth h of a liquid column over a flat
// bed and its depth-averaged velocity u; the populations relax (BGK) to
//   f0 = h - 5 g h^2 / 6 - 2 h |u|^2 / 3
//   f_i = g h^2 / 6  + h (e_i.u) / 3  + h (e_i.u)^2 / 2 - h |u|^2 / 6    (axis directions)
//   f_i = g h^2 / 24 + h (e_i.u) / 12 + h (e_i.u)^2 / 8 - h |u|^2 / 24   (diagonals)
// whose moments are sum f = h, sum e f = h u and sum e e f = g h^2 / 2 I + h u u: the depth-
// averaged mass and momentum of the shallow-water equations, with the hydrostatic pressure
// g h^2 / 2 of the free surface (Trech.Methods.ShallowWater, formal/Trech/Methods/ShallowWater.lean).
// Everything is in lattice units: the node spacing and step are 1, so the particle speed is 1,
// g is g dt^2 / dx and the kinematic viscosity is (tau - 1/2) / 3. Nothing here names a liquid,
// a material or a scenario. Compiled without FP contraction (deterministic numerics).
struct ShallowWaterSpec {
  int nx = 1, ny = 1;
  // Nodes outside the region (null: none). A link into one bounces back: a no-slip wall on the
  // half-way plane. The box faces are walls too; with freeSlipBox they reflect specularly
  // instead (impermeable, no tangential stress), which needs no solid node.
  std::function<bool(int, int)> solid;
  bool freeSlipBox = false;
  double gravity = 0.0;                    // g dt^2 / dx, > 0
  double tau = 1.0;                        // BGK relaxation time, > 1/2
  std::array<double, 2> acceleration{0, 0};  // horizontal body acceleration, a dt^2 / dx
  std::function<double(int, int)> initialDepth;  // h dx^-1 per node, > 0; the liquid starts at rest
};

// The equilibrium populations (velocity set order: rest, +x, +y, -x, -y, +x+y, -x+y, -x-y, +x-y).
void shallowWaterEquilibrium(double h, double ux, double uy, double g, double out[9]);
extern const int kShallowCx[9];
extern const int kShallowCy[9];
extern const double kShallowWeight[9];  // D2Q9 weights: a zero-momentum source adds weight * dh

class ShallowWater {
 public:
  explicit ShallowWater(const ShallowWaterSpec& spec);

  // Advance `steps` steps. Per step and node: macroscopic depth and velocity; the source
  // rate * (target - h) + constant added with zero momentum (D2Q9 weights); BGK collision with
  // the body force h a (Zhou's first-order term, sum e_i F_i = F); streaming with the walls.
  // Returns false, before the failing step changes anything, when a depth is not positive or a
  // value is not finite (the state after the completed steps is kept; see steps()).
  bool advance(std::uint64_t steps);

  std::size_t count() const { return nodeX_.size(); }
  const std::vector<int>& x() const { return nodeX_; }
  const std::vector<int>& y() const { return nodeY_; }
  int at(int x, int y) const;  // node index, -1 outside or solid
  const std::vector<double>& depth() const { return h_; }
  const std::vector<double>& ux() const { return ux_; }
  const std::vector<double>& uy() const { return uy_; }
  // Per node and step (lattice units); sized count(), zero by default.
  std::vector<double>& rate() { return rate_; }
  std::vector<double>& target() { return target_; }
  std::vector<double>& constant() { return constant_; }
  // Change each node's depth by delta[i] keeping its velocity and non-equilibrium part:
  // f += feq(h + delta, u) - feq(h, u). The depth becomes h + delta exactly (up to rounding).
  void nudgeDepth(const std::vector<double>& delta);
  // Change the time step by `ratio` (new dt / old dt) with the lattice parameters of the new step
  // (gravity and acceleration scale with dt^2, tau with the declared viscosity). Each node keeps its
  // depth and physical velocity (u -> u * ratio in lattice units); the non-equilibrium part is
  // scaled by ratio to first order and relaxes within a few steps.
  void rescaleTime(double ratio, double gravity, double tau, std::array<double, 2> acceleration);
  double volume() const;  // sum of depths (lattice units: dx^2 * dx per node)
  std::uint64_t steps() const { return steps_; }
  double maxSpeed() const;  // max |u| over nodes (lattice units: fraction of the particle speed)
  const ShallowWaterSpec& spec() const { return spec_; }

 private:
  void macroscopic();
  ShallowWaterSpec spec_;
  std::vector<int> nodeX_, nodeY_, index_;
  std::vector<std::int32_t> src_;  // per q*node: post-collision slot streamed into this slot
  std::vector<double> f_, post_, h_, ux_, uy_, rate_, target_, constant_;
  std::uint64_t steps_ = 0;
};

}  // namespace trech::lattice
