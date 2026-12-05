#include "trech/core/ShallowWater.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace trech::lattice {

const int kShallowCx[9] = {0, 1, 0, -1, 0, 1, -1, -1, 1};
const int kShallowCy[9] = {0, 0, 1, 0, -1, 1, 1, -1, -1};
const double kShallowWeight[9] = {4.0 / 9, 1.0 / 9, 1.0 / 9, 1.0 / 9, 1.0 / 9, 1.0 / 36, 1.0 / 36, 1.0 / 36, 1.0 / 36};

namespace {
constexpr int kOpp[9] = {0, 3, 4, 1, 2, 7, 8, 5, 6};

int direction(int cx, int cy) {
  for (int q = 0; q < 9; ++q)
    if (kShallowCx[q] == cx && kShallowCy[q] == cy) return q;
  return -1;
}
}  // namespace

// Trech.Methods.ShallowWater: these populations carry h, h u and g h^2/2 delta + h u u (feq_depth,
// feq_momentum_*, feq_flux_*); their third moments are h u_x and h u_y / 3 (feq_third_*); at rest
// they are non-negative for g h <= 6/5 (rest_nonneg).
void shallowWaterEquilibrium(double h, double ux, double uy, double g, double out[9]) {
  const double gh2 = g * h * h, u2 = ux * ux + uy * uy;
  out[0] = h - 5.0 * gh2 / 6.0 - 2.0 * h * u2 / 3.0;
  for (int q = 1; q < 9; ++q) {
    const double eu = kShallowCx[q] * ux + kShallowCy[q] * uy;
    if (q < 5)
      out[q] = gh2 / 6.0 + h * eu / 3.0 + h * eu * eu / 2.0 - h * u2 / 6.0;
    else
      out[q] = gh2 / 24.0 + h * eu / 12.0 + h * eu * eu / 8.0 - h * u2 / 24.0;
  }
}

ShallowWater::ShallowWater(const ShallowWaterSpec& spec) : spec_(spec) {
  if (spec.nx < 1 || spec.ny < 1) throw std::invalid_argument("shallow-water lattice needs a positive shape");
  if (!(spec.gravity > 0)) throw std::invalid_argument("shallow-water lattice needs a positive gravity");
  if (!(spec.tau > 0.5)) throw std::invalid_argument("shallow-water lattice needs tau > 1/2");
  if (spec.freeSlipBox && spec.solid) throw std::invalid_argument("free-slip box walls take no solid nodes");
  if (!spec.initialDepth) throw std::invalid_argument("shallow-water lattice needs an initial depth");
  index_.assign(static_cast<std::size_t>(spec.nx) * static_cast<std::size_t>(spec.ny), -1);
  for (int y = 0; y < spec.ny; ++y)
    for (int x = 0; x < spec.nx; ++x) {
      if (spec.solid && spec.solid(x, y)) continue;
      index_[static_cast<std::size_t>(y) * static_cast<std::size_t>(spec.nx) + static_cast<std::size_t>(x)] =
          static_cast<int>(nodeX_.size());
      nodeX_.push_back(x); nodeY_.push_back(y);
    }
  const std::size_t N = count();
  if (!N) throw std::invalid_argument("shallow-water lattice has no fluid node");
  src_.assign(9 * N, 0);
  for (std::size_t n = 0; n < N; ++n)
    for (int q = 0; q < 9; ++q) {
      const int x = nodeX_[n], y = nodeY_[n], sx = x - kShallowCx[q], sy = y - kShallowCy[q];
      const int s = at(sx, sy);
      std::int32_t slot;
      if (s >= 0) {
        slot = static_cast<std::int32_t>(static_cast<std::size_t>(q) * N + static_cast<std::size_t>(s));
      } else if (spec.freeSlipBox) {
        // Specular reflection at the half-way plane of each box face the source lies beyond:
        // that axis keeps this node's coordinate and its velocity component changes sign.
        const bool xout = sx < 0 || sx >= spec.nx, yout = sy < 0 || sy >= spec.ny;
        const int rx = xout ? x : sx, ry = yout ? y : sy;
        const int p = direction(xout ? -kShallowCx[q] : kShallowCx[q], yout ? -kShallowCy[q] : kShallowCy[q]);
        slot = static_cast<std::int32_t>(static_cast<std::size_t>(p) * N + static_cast<std::size_t>(at(rx, ry)));
      } else {
        slot = static_cast<std::int32_t>(static_cast<std::size_t>(kOpp[q]) * N + n);  // bounce-back
      }
      src_[static_cast<std::size_t>(q) * N + n] = slot;
    }
  f_.assign(9 * N, 0.0); post_.assign(9 * N, 0.0);
  h_.assign(N, 0.0); ux_.assign(N, 0.0); uy_.assign(N, 0.0);
  rate_.assign(N, 0.0); target_.assign(N, 0.0); constant_.assign(N, 0.0);
  double eq[9];
  for (std::size_t n = 0; n < N; ++n) {
    const double h = spec.initialDepth(nodeX_[n], nodeY_[n]);
    if (!(h > 0) || !std::isfinite(h)) throw std::invalid_argument("shallow-water lattice needs positive finite depths");
    shallowWaterEquilibrium(h, 0.0, 0.0, spec.gravity, eq);
    for (int q = 0; q < 9; ++q) f_[static_cast<std::size_t>(q) * N + n] = eq[q];
  }
  spec_.initialDepth = nullptr;  // read once; a caller's capture need not outlive construction
  macroscopic();
}

int ShallowWater::at(int x, int y) const {
  if (x < 0 || y < 0 || x >= spec_.nx || y >= spec_.ny) return -1;
  return index_[static_cast<std::size_t>(y) * static_cast<std::size_t>(spec_.nx) + static_cast<std::size_t>(x)];
}

void ShallowWater::macroscopic() {
  const std::size_t N = count();
  for (std::size_t n = 0; n < N; ++n) {
    double h = 0, mx = 0, my = 0;
    for (int q = 0; q < 9; ++q) {
      const double v = f_[static_cast<std::size_t>(q) * N + n];
      h += v; mx += kShallowCx[q] * v; my += kShallowCy[q] * v;
    }
    h_[n] = h;
    ux_[n] = h > 0 ? mx / h : 0.0;
    uy_[n] = h > 0 ? my / h : 0.0;
  }
}

bool ShallowWater::advance(std::uint64_t steps) {
  const std::size_t N = count();
  const double g = spec_.gravity, omega = 1.0 / spec_.tau, ax = spec_.acceleration[0], ay = spec_.acceleration[1];
  double eq[9];
  for (std::uint64_t s = 0; s < steps; ++s) {
    for (std::size_t n = 0; n < N; ++n)
      if (!(h_[n] > 0) || !std::isfinite(h_[n]) || !std::isfinite(ux_[n]) || !std::isfinite(uy_[n])) return false;
    for (std::size_t n = 0; n < N; ++n) {
      const double h = h_[n];
      shallowWaterEquilibrium(h, ux_[n], uy_[n], g, eq);
      const double dh = rate_[n] * (target_[n] - h) + constant_[n];
      const double fx = h * ax, fy = h * ay;
      for (int q = 0; q < 9; ++q) {
        const std::size_t k = static_cast<std::size_t>(q) * N + n;
        // Zhou's body-force term: (e_i . F) / 6 on the moving directions, so sum e_i F_i = F
        // (Trech.Methods.ShallowWater.force_moment_x); the source w_i dh adds dh and no momentum
        // (source_depth, source_momentum_x).
        const double force = q ? (kShallowCx[q] * fx + kShallowCy[q] * fy) / 6.0 : 0.0;
        post_[k] = f_[k] - omega * (f_[k] - eq[q]) + force + kShallowWeight[q] * dh;
      }
    }
    for (std::size_t k = 0; k < 9 * N; ++k) f_[k] = post_[static_cast<std::size_t>(src_[k])];
    macroscopic();
    ++steps_;
  }
  return true;
}

// Trech.Methods.ShallowWater.nudge_depth, nudge_momentum_x: delta of depth, the velocity kept.
void ShallowWater::nudgeDepth(const std::vector<double>& delta) {
  const std::size_t N = count();
  if (delta.size() != N) throw std::invalid_argument("nudgeDepth needs one value per node");
  double before[9], after[9];
  for (std::size_t n = 0; n < N; ++n) {
    if (delta[n] == 0.0) continue;
    shallowWaterEquilibrium(h_[n], ux_[n], uy_[n], spec_.gravity, before);
    shallowWaterEquilibrium(h_[n] + delta[n], ux_[n], uy_[n], spec_.gravity, after);
    for (int q = 0; q < 9; ++q) f_[static_cast<std::size_t>(q) * N + n] += after[q] - before[q];
  }
  macroscopic();
}

// Trech.Methods.ShallowWater.rescale_depth, rescale_momentum_x: the depth kept, the lattice
// momentum scaled by the ratio (the physical velocity kept).
void ShallowWater::rescaleTime(double ratio, double gravity, double tau, std::array<double, 2> acceleration) {
  if (!(ratio > 0) || !(gravity > 0) || !(tau > 0.5)) throw std::invalid_argument("invalid shallow-water time rescale");
  const std::size_t N = count();
  double before[9], after[9];
  for (std::size_t n = 0; n < N; ++n) {
    shallowWaterEquilibrium(h_[n], ux_[n], uy_[n], spec_.gravity, before);
    shallowWaterEquilibrium(h_[n], ratio * ux_[n], ratio * uy_[n], gravity, after);
    for (int q = 0; q < 9; ++q) {
      double& f = f_[static_cast<std::size_t>(q) * N + n];
      f = after[q] + ratio * (f - before[q]);
    }
  }
  spec_.gravity = gravity; spec_.tau = tau; spec_.acceleration = acceleration;
  macroscopic();
}

double ShallowWater::volume() const {
  double v = 0;
  for (double h : h_) v += h;
  return v;
}

double ShallowWater::maxSpeed() const {
  double m = 0;
  for (std::size_t n = 0; n < count(); ++n) m = std::max(m, std::hypot(ux_[n], uy_[n]));
  return m;
}

}  // namespace trech::lattice
