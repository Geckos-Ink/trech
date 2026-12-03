#pragma once
#include <array>
#include <cstddef>
#include <vector>
namespace trech {
// Enclosed volume and surface area of a closed, consistently oriented triangle mesh, with their
// gradients with respect to the vertices, and the umbrella Laplacian of a per-vertex value. Numerical geometry only: no material, force or
// physical law is introduced, and the caller decides what the volume and area mean.
//
// Two vertex parameterisations are supported:
//  - Cartesian: coordinates are 3 * vertexCount values (x, y, z per vertex); gradients are the
//    full 3-vectors dV/dp_i and dA/dp_i, stored the same way.
//  - Radial (a mesh built with unit `directions`): coordinates are one radius per vertex, the
//    vertex sits at directions[i] * radius[i], and gradients are the radial derivatives
//    dV/dr_i = u_i . dV/dp_i and dA/dr_i = u_i . dA/dp_i.
//
// Volume is the divergence-theorem sum over faces of a . (b x c) / 6; area is the sum of
// |(b - a) x (c - a)| / 2 with the norm taken as hypot(hypot(x, y), z). The faces are visited in
// declared order and every product is written out in the same order a JavaScript loop would use,
// and the translation unit is compiled without floating-point contraction, so the results match
// that loop bit for bit under the engine's deterministic host math.
class TriangleMesh {
public:
  using Face = std::array<std::size_t, 3>;
  // Throws std::invalid_argument unless every face indexes a distinct triple of vertices and
  // every directed edge has exactly one reverse (closed, manifold, consistently oriented).
  // `directions` is empty (Cartesian) or one finite unit-length vector per vertex (radial).
  TriangleMesh(std::size_t vertexCount, std::vector<Face> faces,
               std::vector<std::array<double, 3>> directions = {});

  struct Measures {
    double volume = 0;
    double area = 0;
  };
  // `coordinates` holds coordinateCount() values. `volumeGradient` and `areaGradient` are
  // optional (nullptr skips them); when given they are overwritten with coordinateCount() values.
  // A face whose cross product has norm <= 1e-12 contributes no area gradient. Throws
  // std::invalid_argument on a wrong coordinate count or a non-finite coordinate.
  Measures measure(const std::vector<double>& coordinates, std::vector<double>* volumeGradient,
                   std::vector<double>* areaGradient) const;

  // Umbrella (graph) Laplacian of one value per vertex over the mesh's edge neighbours:
  // lap_i = v_i - (sum of v_j over the neighbours j of i) / |N(i)|. Returns the smoothness
  // sum_i lap_i^2. `laplacian` and `halfGradient` are optional (nullptr skips them); when given
  // they are overwritten with vertexCount() values, halfGradient_i = lap_i - sum_j lap_j / |N(j)|
  // over the neighbours j of i, which is half of d/dv_i of the smoothness. Numerical geometry
  // only: the caller decides what the values and the smoothness mean (for example a bending
  // penalty on a radial membrane). Sums run in neighbours() order, so the results match a
  // JavaScript loop over the same lists bit for bit. Throws std::invalid_argument on a wrong
  // count or a non-finite value.
  double umbrella(const std::vector<double>& values, std::vector<double>* laplacian,
                  std::vector<double>* halfGradient) const;
  // Edge neighbours of each vertex, in first-seen order: faces in declared order, and within a
  // face the edges (f0,f1), (f1,f2), (f2,f0), each adding b to a's list and a to b's if absent.
  const std::vector<std::vector<std::size_t>>& neighbors() const { return neighbors_; }

  bool radial() const { return !directions_.empty(); }
  std::size_t vertexCount() const { return vertexCount_; }
  std::size_t faceCount() const { return faces_.size(); }
  std::size_t coordinateCount() const { return radial() ? vertexCount_ : 3 * vertexCount_; }

private:
  std::size_t vertexCount_;
  std::vector<Face> faces_;
  std::vector<std::array<double, 3>> directions_;
  std::vector<std::vector<std::size_t>> neighbors_;
};
}
