// Closed triangle-mesh geometry (TriangleMesh): exact volume/area on a cube, gradients against
// central finite differences in both parameterisations, radial/Cartesian agreement, the umbrella
// Laplacian (neighbour order, a JavaScript-order loop matched bit for bit, its half gradient
// against finite differences, zero on constants), and refusal of open, inconsistently oriented or
// malformed meshes.
#include "trech/core/TriangleMesh.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
using trech::TriangleMesh;
using Faces = std::vector<TriangleMesh::Face>;

// Unit cube [0,1]^3, outward-oriented (counter-clockwise seen from outside).
const std::vector<double> kCube = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0,
                                   0, 0, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1};
const Faces kCubeFaces = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4},
                          {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};

// Regular octahedron as a radial mesh: six axis directions.
const std::vector<std::array<double, 3>> kOctaDirs = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                                                      {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
const Faces kOctaFaces = {{0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4},
                          {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}};

bool rejects(std::size_t n, Faces faces, std::vector<std::array<double, 3>> dirs = {}) {
  try {
    TriangleMesh mesh(n, std::move(faces), std::move(dirs));
  } catch (const std::invalid_argument&) {
    return true;
  }
  return false;
}

void checkGradients(const TriangleMesh& mesh, std::vector<double> x) {
  std::vector<double> gV, gA;
  mesh.measure(x, &gV, &gA);
  const double h = 1e-6;
  for (std::size_t i = 0; i < x.size(); ++i) {
    const double keep = x[i];
    x[i] = keep + h;
    const auto plus = mesh.measure(x, nullptr, nullptr);
    x[i] = keep - h;
    const auto minus = mesh.measure(x, nullptr, nullptr);
    x[i] = keep;
    require(std::abs((plus.volume - minus.volume) / (2 * h) - gV[i]) < 1e-7, "volume gradient disagrees with finite difference");
    require(std::abs((plus.area - minus.area) / (2 * h) - gA[i]) < 1e-7, "area gradient disagrees with finite difference");
  }
}
}  // namespace

int main() {
  try {
    TriangleMesh cube(8, kCubeFaces);
    require(!cube.radial() && cube.coordinateCount() == 24, "Cartesian cube has 3n coordinates");
    const auto m = cube.measure(kCube, nullptr, nullptr);
    require(std::abs(m.volume - 1.0) < 1e-15 && std::abs(m.area - 6.0) < 1e-15, "unit cube measures");
    // Translating a closed mesh leaves its measures unchanged.
    std::vector<double> shifted = kCube;
    for (std::size_t i = 0; i < shifted.size(); ++i) shifted[i] += (i % 3 == 0 ? 3.5 : -2.0);
    const auto s = cube.measure(shifted, nullptr, nullptr);
    require(std::abs(s.volume - 1.0) < 1e-12 && std::abs(s.area - 6.0) < 1e-12, "measures are translation invariant");
    std::vector<double> skewed = kCube;
    skewed[18] = 1.3; skewed[20] = 1.4;  // move vertex 6 off the corner
    checkGradients(cube, skewed);

    TriangleMesh octa(6, kOctaFaces, kOctaDirs);
    require(octa.radial() && octa.coordinateCount() == 6, "radial mesh has one coordinate per vertex");
    const auto o = octa.measure(std::vector<double>(6, 1.0), nullptr, nullptr);
    require(std::abs(o.volume - 4.0 / 3.0) < 1e-15, "unit octahedron volume is 4/3");
    require(std::abs(o.area - 4.0 * std::sqrt(3.0)) < 1e-14, "unit octahedron area is 4 sqrt 3");
    const std::vector<double> radii = {1.1, 0.9, 1.2, 0.8, 1.05, 0.95};
    checkGradients(octa, radii);
    // The radial mesh measures the same surface as the Cartesian mesh at those positions, and its
    // radial gradient is the Cartesian gradient projected on each direction.
    TriangleMesh octaCartesian(6, kOctaFaces);
    std::vector<double> xyz;
    for (std::size_t i = 0; i < 6; ++i)
      for (std::size_t d = 0; d < 3; ++d) xyz.push_back(kOctaDirs[i][d] * radii[i]);
    std::vector<double> rV, rA, cV, cA;
    const auto r = octa.measure(radii, &rV, &rA);
    const auto c = octaCartesian.measure(xyz, &cV, &cA);
    require(r.volume == c.volume && r.area == c.area, "radial and Cartesian measures agree exactly");
    for (std::size_t i = 0; i < 6; ++i) {
      double pV = 0, pA = 0;
      for (std::size_t d = 0; d < 3; ++d) {
        pV += kOctaDirs[i][d] * cV[3 * i + d];
        pA += kOctaDirs[i][d] * cA[3 * i + d];
      }
      require(std::abs(pV - rV[i]) < 1e-15 && std::abs(pA - rA[i]) < 1e-15, "radial gradient is the projected Cartesian gradient");
    }

    // Umbrella Laplacian. The octahedron's vertices each touch the four others off their axis.
    for (std::size_t i = 0; i < 6; ++i) {
      const auto& nb = octa.neighbors()[i];
      require(nb.size() == 4, "every octahedron vertex has four edge neighbours");
      for (std::size_t j : nb) require(j != i && j != (i ^ 1u), "an octahedron vertex neighbours its own axis");
    }
    // First-seen order: face {0, 2, 4} adds 2 then 4 to vertex 0's list.
    require(octa.neighbors()[0][0] == 2 && octa.neighbors()[0][1] == 4, "neighbours follow first-seen face order");
    std::vector<double> lap, half;
    const double flat = octa.umbrella(std::vector<double>(6, 2.5), &lap, &half);
    require(flat == 0.0, "a constant has zero umbrella smoothness");
    for (std::size_t i = 0; i < 6; ++i) require(lap[i] == 0.0 && half[i] == 0.0, "a constant has zero Laplacian");
    const double smooth = octa.umbrella(radii, &lap, &half);
    // The loop a JavaScript caller would write over the same neighbour lists, in the same order.
    std::vector<double> jsLap(6), jsHalf(6);
    double jsSmooth = 0;
    for (std::size_t i = 0; i < 6; ++i) {
      const auto& nb = octa.neighbors()[i];
      double mean = 0;
      for (std::size_t k = 0; k < nb.size(); ++k) mean += radii[nb[k]];
      jsLap[i] = radii[i] - mean / static_cast<double>(nb.size());
      jsSmooth += jsLap[i] * jsLap[i];
    }
    for (std::size_t i = 0; i < 6; ++i) {
      const auto& nb = octa.neighbors()[i];
      jsHalf[i] = jsLap[i];
      for (std::size_t k = 0; k < nb.size(); ++k) jsHalf[i] -= jsLap[nb[k]] / static_cast<double>(octa.neighbors()[nb[k]].size());
    }
    require(smooth == jsSmooth, "umbrella smoothness matches the JavaScript-order loop exactly");
    for (std::size_t i = 0; i < 6; ++i)
      require(lap[i] == jsLap[i] && half[i] == jsHalf[i], "umbrella Laplacian and gradient match the loop exactly");
    std::vector<double> probe = radii;
    for (std::size_t i = 0; i < 6; ++i) {
      const double h = 1e-6, keep = probe[i];
      probe[i] = keep + h;
      const double plus = octa.umbrella(probe, nullptr, nullptr);
      probe[i] = keep - h;
      const double minus = octa.umbrella(probe, nullptr, nullptr);
      probe[i] = keep;
      require(std::abs((plus - minus) / (2 * h) - 2 * half[i]) < 1e-8, "umbrella half gradient disagrees with finite difference");
    }
    bool umbrellaCount = false;
    try { octa.umbrella(std::vector<double>(5, 1.0), nullptr, nullptr); } catch (const std::invalid_argument&) { umbrellaCount = true; }
    require(umbrellaCount, "a wrong umbrella value count is refused");

    // Refusals.
    Faces open = kCubeFaces; open.pop_back();
    require(rejects(8, open), "an open mesh is refused");
    Faces flipped = kCubeFaces; std::swap(flipped[0][1], flipped[0][2]);
    require(rejects(8, flipped), "an inconsistently oriented face is refused");
    Faces degenerate = kCubeFaces; degenerate[0] = {0, 0, 1};
    require(rejects(8, degenerate), "a face repeating a vertex is refused");
    Faces outOfRange = kCubeFaces; outOfRange[0][0] = 8;
    require(rejects(8, outOfRange), "a face index out of range is refused");
    require(rejects(9, kCubeFaces), "an unused vertex is refused");
    auto badDirs = kOctaDirs; badDirs[0] = {2, 0, 0};
    require(rejects(6, kOctaFaces, badDirs), "a non-unit direction is refused");
    bool wrongLength = false;
    try { cube.measure(std::vector<double>(23, 0.0), nullptr, nullptr); } catch (const std::invalid_argument&) { wrongLength = true; }
    require(wrongLength, "a wrong coordinate count is refused");
    bool nonFinite = false;
    std::vector<double> nan = kCube; nan[4] = std::nan("");
    try { cube.measure(nan, nullptr, nullptr); } catch (const std::invalid_argument&) { nonFinite = true; }
    require(nonFinite, "a non-finite coordinate is refused");
  } catch (const std::exception& error) {
    std::cerr << "test_triangle_mesh failed: " << error.what() << "\n";
    return 1;
  }
  std::cout << "test_triangle_mesh passed\n";
  return 0;
}
