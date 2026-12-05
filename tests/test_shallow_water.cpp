// Shallow-water lattice Boltzmann kernel (trech/core/ShallowWater.hpp), against exact and
// analytic results of the shallow-water equations:
//  1. the equilibrium's moments are the depth, the momentum and the momentum flux
//     g h^2 / 2 I + h u u (Trech.Methods.ShallowWater);
//  2. a lake at rest stays at rest, in a free-slip box and in a bounce-back cylinder;
//  3. a disturbed closed basin keeps its volume (both wall kinds);
//  4. a box seiche oscillates at c k with c = sqrt(g H), k = pi / L (linear long-wave limit), and
//     decays at (tau - 1/2)(1 - g H) k^2 / 2, the Chapman-Enskog rate of this equilibrium (its third
//     moment is h u, not the c^2 h u of a pressure linear in h, so a compressive wave sees a
//     longitudinal viscosity 3 (1 - g H) times the shear viscosity nu = (tau - 1/2) / 3, against
//     the 1 of the shallow-water equations' nu laplacian(u));
//  5. the first sloshing mode of a cylinder oscillates at c j'_11 / R (j'_11 = 1.8412, the first
//     zero of the Bessel derivative J1');
//  6. a constant horizontal acceleration a tilts the surface to the slope a / g;
//  7. the exchange source: a relaxation follows (1 - r)^n exactly, a constant adds its volume;
//  8. a depth nudge keeps the velocity;
//  9. a time-step rescale keeps the depth, the volume and the physical velocity, and a seiche
//     advanced over the same physical time at two alternating steps matches one at a fixed step.
#include "trech/core/ShallowWater.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using trech::lattice::ShallowWater;
using trech::lattice::ShallowWaterSpec;

namespace {
int failures = 0;
void check(bool ok, const std::string& message) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message.c_str()); ++failures; }
}
constexpr double kPi = 3.14159265358979323846;

double maxAbsDepthChange(const ShallowWater& w, double h0) {
  double m = 0;
  for (double h : w.depth()) m = std::max(m, std::abs(h - h0));
  return m;
}

// Times of the upward zero crossings of a sampled signal (linear interpolation).
std::vector<double> upCrossings(const std::vector<double>& s) {
  std::vector<double> t;
  for (std::size_t i = 1; i < s.size(); ++i)
    if (s[i - 1] < 0 && s[i] >= 0) t.push_back(static_cast<double>(i - 1) + s[i - 1] / (s[i - 1] - s[i]));
  return t;
}

void equilibriumMoments() {
  const double g = 0.0137;
  for (const auto& [h, ux, uy] : std::vector<std::array<double, 3>>{{1.0, 0.0, 0.0}, {7.3, 0.031, -0.012}, {0.4, -0.08, 0.05}}) {
    double f[9];
    trech::lattice::shallowWaterEquilibrium(h, ux, uy, g, f);
    double m0 = 0, mx = 0, my = 0, pxx = 0, pyy = 0, pxy = 0;
    for (int q = 0; q < 9; ++q) {
      const double cx = trech::lattice::kShallowCx[q], cy = trech::lattice::kShallowCy[q];
      m0 += f[q]; mx += cx * f[q]; my += cy * f[q];
      pxx += cx * cx * f[q]; pyy += cy * cy * f[q]; pxy += cx * cy * f[q];
    }
    const double tol = 1e-14 * (1 + h * h);
    check(std::abs(m0 - h) < tol, "equilibrium depth moment");
    check(std::abs(mx - h * ux) < tol && std::abs(my - h * uy) < tol, "equilibrium momentum moment");
    check(std::abs(pxx - (0.5 * g * h * h + h * ux * ux)) < tol, "equilibrium momentum flux xx");
    check(std::abs(pyy - (0.5 * g * h * h + h * uy * uy)) < tol, "equilibrium momentum flux yy");
    check(std::abs(pxy - h * ux * uy) < tol, "equilibrium momentum flux xy");
  }
  double w = 0;
  for (double v : trech::lattice::kShallowWeight) w += v;
  check(std::abs(w - 1) < 1e-15, "D2Q9 weights sum to one");
}

ShallowWaterSpec box(int nx, int ny, double g, double tau, std::function<double(int, int)> depth) {
  ShallowWaterSpec s;
  s.nx = nx; s.ny = ny; s.freeSlipBox = true; s.gravity = g; s.tau = tau; s.initialDepth = std::move(depth);
  return s;
}

ShallowWaterSpec cylinder(int r, double g, double tau, std::function<double(int, int)> depth) {
  ShallowWaterSpec s;
  s.nx = s.ny = 2 * r; s.gravity = g; s.tau = tau; s.initialDepth = std::move(depth);
  s.solid = [r](int x, int y) { return std::hypot(x + 0.5 - r, y + 0.5 - r) > r; };
  return s;
}

void lakeAtRestAndVolume() {
  const double g = 0.009, H = 10;
  {
    ShallowWater w(box(20, 12, g, 0.6, [&](int, int) { return H; }));
    check(w.advance(2000), "lake at rest (box) advanced");
    check(maxAbsDepthChange(w, H) < 1e-12 && w.maxSpeed() < 1e-14, "a lake at rest in a box moved");
  }
  {
    ShallowWater w(cylinder(12, g, 0.6, [&](int, int) { return H; }));
    check(w.advance(2000), "lake at rest (cylinder) advanced");
    check(maxAbsDepthChange(w, H) < 1e-12 && w.maxSpeed() < 1e-14, "a lake at rest in a cylinder moved");
  }
  for (int kind = 0; kind < 2; ++kind) {
    auto bump = [&](int x, int y) { return H + 0.5 * std::exp(-((x - 7.0) * (x - 7.0) + (y - 9.0) * (y - 9.0)) / 8.0); };
    ShallowWater w(kind ? cylinder(12, g, 0.55, bump) : box(24, 18, g, 0.55, bump));
    const double v0 = w.volume();
    check(w.advance(3000), "disturbed basin advanced");
    const double drift = std::abs(w.volume() - v0) / v0;
    std::printf("volume drift (%s): %.2e, max speed %.3e\n", kind ? "cylinder, bounce-back" : "box, free slip", drift, w.maxSpeed());
    check(drift < 1e-13, std::string("a closed basin lost volume: ") + (kind ? "cylinder" : "box"));
    check(w.maxSpeed() > 1e-6, "the disturbance did not move the liquid");
  }
}

void boxSeiche() {
  const int nx = 64;
  const double H = 10, c = 0.3, g = c * c / H, A = 0.01, tau = 0.6, nu = (tau - 0.5) / 3.0, k = kPi / nx;
  ShallowWater w(box(nx, 1, g, tau, [&](int x, int) { return H + A * std::cos(k * (x + 0.5)); }));
  std::vector<double> amp;
  const int steps = 3 * static_cast<int>(2 * nx / c);
  for (int s = 0; s <= steps; ++s) {
    double a = 0;
    for (std::size_t n = 0; n < w.count(); ++n) a += (w.depth()[n] - H) * std::cos(k * (w.x()[n] + 0.5));
    amp.push_back(2.0 * a / nx);
    if (s < steps) w.advance(1);
  }
  // Phase-shift the cosine to a sine: crossings of the projected mode amplitude.
  const auto t = upCrossings(amp);
  check(t.size() >= 3, "seiche: too few crossings");
  if (t.size() < 3) return;
  const double period = (t.back() - t.front()) / static_cast<double>(t.size() - 1);
  const double omega = 2 * kPi / period, exact = c * k;
  // Decay of the envelope: peaks |amp| at half periods around the first and last crossings.
  double first = 0, last = 0;
  for (std::size_t i = 0; i < amp.size() / 3; ++i) first = std::max(first, std::abs(amp[i]));
  for (std::size_t i = 2 * amp.size() / 3; i < amp.size(); ++i) last = std::max(last, std::abs(amp[i]));
  const double gamma = std::log(first / last) / (2.0 * static_cast<double>(amp.size()) / 3.0);
  const double longitudinal = (tau - 0.5) * (1 - g * H) * k * k / 2;
  std::printf("box seiche: omega %.6f (c k %.6f, %+.3f%%); decay %.4e per step ((tau-1/2)(1-gH)k^2/2 %.4e, "
              "shallow-water nu k^2/2 %.4e)\n", omega, exact, 100 * (omega / exact - 1), gamma, longitudinal, nu * k * k / 2);
  check(std::abs(omega / exact - 1) < 2e-3, "box seiche frequency is not c k");
  check(std::abs(gamma / longitudinal - 1) < 0.03, "box seiche decay is not the kernel's longitudinal rate");
}

void cylinderSloshing() {
  const int r = 24;
  const double H = 10, c = 0.3, g = c * c / H, A = 0.01;
  ShallowWater w(cylinder(r, g, 0.55, [&](int x, int) { return H + A * (x + 0.5 - r) / r; }));
  std::vector<double> amp;
  const double j11 = 1.8411837813406593, exact = c * j11 / r;
  const int steps = static_cast<int>(4 * 2 * kPi / exact);
  for (int s = 0; s <= steps; ++s) {
    double a = 0;
    for (std::size_t n = 0; n < w.count(); ++n) a += (w.depth()[n] - H) * (w.x()[n] + 0.5 - r);
    amp.push_back(a);
    if (s < steps) w.advance(1);
  }
  const auto t = upCrossings(amp);
  check(t.size() >= 3, "cylinder sloshing: too few crossings");
  if (t.size() < 3) return;
  const double omega = 2 * kPi * static_cast<double>(t.size() - 1) / (t.back() - t.front());
  std::printf("cylinder sloshing: omega %.6f (c j'11 / R %.6f, %+.3f%%)\n", omega, exact, 100 * (omega / exact - 1));
  // The staircase wall of a radius-24 disc moves the effective radius by a fraction of a node.
  check(std::abs(omega / exact - 1) < 0.02, "cylinder sloshing frequency is not c j'11 / R");
}

void tilt() {
  const int nx = 40;
  const double H = 10, g = 0.009, a = 2e-5;
  auto s = box(nx, 1, g, 1.0, [&](int, int) { return H; });
  s.acceleration = {a, 0};
  ShallowWater w(s);
  const double v0 = w.volume();
  check(w.advance(40000), "tilt advanced");
  double sx = 0, sy = 0, sxx = 0, sxy = 0;
  for (std::size_t n = 0; n < w.count(); ++n) {
    const double x = w.x()[n], y = w.depth()[n];
    sx += x; sy += y; sxx += x * x; sxy += x * y;
  }
  const double m = static_cast<double>(w.count());
  const double slope = (m * sxy - sx * sy) / (m * sxx - sx * sx);
  std::printf("tilt: slope %.6e (a/g %.6e, %+.3f%%), max speed %.2e\n", slope, a / g, 100 * (slope / (a / g) - 1), w.maxSpeed());
  check(std::abs(slope / (a / g) - 1) < 0.01, "a horizontal acceleration did not tilt the surface to a / g");
  check(std::abs(w.volume() - v0) / v0 < 1e-13, "the tilted basin lost volume");
}

void sources() {
  const double H = 10;
  ShallowWater w(box(6, 5, 0.009, 0.7, [&](int, int) { return H; }));
  for (auto& r : w.rate()) r = 0.01;
  for (auto& t : w.target()) t = 12;
  check(w.advance(100), "relaxation advanced");
  const double exact = 12 - 2 * std::pow(0.99, 100);
  check(maxAbsDepthChange(w, exact) < 1e-12 && w.maxSpeed() < 1e-14, "a uniform relaxation is not (1 - r)^n");
  for (auto& r : w.rate()) r = 0;
  for (auto& k : w.constant()) k = 1e-4;
  const double v0 = w.volume();
  check(w.advance(50), "load advanced");
  check(std::abs(w.volume() - v0 - 30 * 50 * 1e-4) < 1e-11, "a constant source did not add its volume");
}

void nudge() {
  const double H = 10;
  ShallowWater w(box(16, 8, 0.009, 0.6, [&](int x, int) { return H + 0.2 * std::sin(0.4 * x); }));
  w.advance(40);
  const auto ux = w.ux(), uy = w.uy(), h = w.depth();
  std::vector<double> delta(w.count());
  for (std::size_t n = 0; n < delta.size(); ++n) delta[n] = 0.05 * std::cos(0.3 * static_cast<double>(n));
  w.nudgeDepth(delta);
  double du = 0, dh = 0;
  for (std::size_t n = 0; n < delta.size(); ++n) {
    du = std::max(du, std::abs(w.ux()[n] - ux[n]) + std::abs(w.uy()[n] - uy[n]));
    dh = std::max(dh, std::abs(w.depth()[n] - h[n] - delta[n]));
  }
  check(du < 1e-15 && dh < 1e-13, "a depth nudge changed the velocity or missed its depth");
}

void rescale() {
  const int nx = 64;
  const double H = 10, c = 0.3, A = 0.01, k = kPi / nx;
  // In units of the reference step: g scales with dt^2 and tau - 1/2 = 3 nu dt / dx^2 with dt.
  auto spec = [&](double dt) {
    return box(nx, 1, c * c / H * dt * dt, 0.5 + 0.1 * dt, [&](int x, int) { return H + A * std::cos(k * (x + 0.5)); });
  };
  // Reference: dt = 1 for 600 steps. Alternating: 0.8 for 250 steps (200), 1.25 for 160 (200), 1 for 200.
  ShallowWater fixed(spec(1.0));
  fixed.advance(600);
  ShallowWater alt(spec(1.0));
  const double v0 = alt.volume();
  auto toDt = [&](double from, double to) {
    const auto s = spec(to);
    const auto h = alt.depth();
    alt.rescaleTime(to / from, s.gravity, s.tau, s.acceleration);
    double dh = 0;
    for (std::size_t n = 0; n < h.size(); ++n) dh = std::max(dh, std::abs(alt.depth()[n] - h[n]));
    check(dh < 1e-13, "a time rescale changed the depth");
  };
  const double u = alt.ux()[3];
  toDt(1.0, 0.8);
  check(std::abs(alt.ux()[3] - 0.8 * u) < 1e-15, "a time rescale did not keep the physical velocity");
  alt.advance(250);
  toDt(0.8, 1.25);
  alt.advance(160);
  toDt(1.25, 1.0);
  alt.advance(200);
  double diff = 0;
  for (std::size_t n = 0; n < alt.count(); ++n) diff = std::max(diff, std::abs(alt.depth()[n] - fixed.depth()[n]));
  std::printf("rescaled seiche: max depth difference %.3e (amplitude %.0e)\n", diff, A);
  check(diff < 0.02 * A, "a seiche advanced at alternating steps does not match the fixed step");
  check(std::abs(alt.volume() - v0) / v0 < 1e-13, "a time rescale changed the volume");
}
}  // namespace

int main() {
  equilibriumMoments();
  lakeAtRestAndVolume();
  boxSeiche();
  cylinderSloshing();
  tilt();
  sources();
  nudge();
  rescale();
  if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
  std::printf("shallow-water lattice: all checks passed\n");
  return 0;
}
