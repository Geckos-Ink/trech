#include "trech/core/TriangleMesh.hpp"
#include "trech/js/DeterministicMath.h"
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>
namespace trech {
namespace {
using Vec = std::array<double, 3>;
Vec cross(const Vec& u, const Vec& v) {
  return {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
}
double dot(const Vec& u, const Vec& v) { return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]; }
Vec minus(const Vec& u, const Vec& v) { return {u[0] - v[0], u[1] - v[1], u[2] - v[2]}; }
constexpr std::size_t kMaxVertices = 1u << 20;
constexpr std::size_t kMaxFaces = 1u << 21;
}  // namespace

TriangleMesh::TriangleMesh(std::size_t vertexCount, std::vector<Face> faces,
                           std::vector<std::array<double, 3>> directions)
    : vertexCount_(vertexCount), faces_(std::move(faces)), directions_(std::move(directions)) {
  if (vertexCount_ < 4 || vertexCount_ > kMaxVertices)
    throw std::invalid_argument("a closed triangle mesh needs between 4 and 2^20 vertices");
  if (faces_.size() < 4 || faces_.size() > kMaxFaces)
    throw std::invalid_argument("a closed triangle mesh needs between 4 and 2^21 faces");
  if (!directions_.empty()) {
    if (directions_.size() != vertexCount_)
      throw std::invalid_argument("radial mesh needs one direction per vertex");
    for (const auto& d : directions_) {
      const double norm = std::sqrt(dot(d, d));
      if (!std::isfinite(norm) || std::abs(norm - 1.0) > 1e-9)
        throw std::invalid_argument("radial mesh directions must be finite unit vectors");
    }
  }
  // Each directed edge (a -> b) must appear once and its reverse (b -> a) once: the surface is
  // then closed, two faces meet along every edge, and the faces are consistently oriented.
  std::map<std::pair<std::size_t, std::size_t>, int> directed;
  std::vector<bool> used(vertexCount_, false);
  for (const auto& f : faces_) {
    for (std::size_t k = 0; k < 3; ++k) {
      if (f[k] >= vertexCount_) throw std::invalid_argument("face indexes a missing vertex");
      used[f[k]] = true;
    }
    if (f[0] == f[1] || f[1] == f[2] || f[2] == f[0])
      throw std::invalid_argument("face repeats a vertex");
    for (std::size_t k = 0; k < 3; ++k) {
      if (++directed[{f[k], f[(k + 1) % 3]}] > 1)
        throw std::invalid_argument("an edge is shared in the same direction: mesh is not consistently oriented or not manifold");
    }
  }
  for (const auto& [edge, count] : directed) {
    (void)count;
    if (directed.find({edge.second, edge.first}) == directed.end())
      throw std::invalid_argument("an edge has no reverse: mesh is not closed");
  }
  for (bool u : used)
    if (!u) throw std::invalid_argument("a vertex belongs to no face");
  neighbors_.assign(vertexCount_, {});
  auto link = [&](std::size_t a, std::size_t b) {
    auto& list = neighbors_[a];
    for (std::size_t j : list)
      if (j == b) return;
    list.push_back(b);
  };
  for (const auto& f : faces_)
    for (std::size_t k = 0; k < 3; ++k) {
      const std::size_t a = f[k], b = f[(k + 1) % 3];
      link(a, b);
      link(b, a);
    }
}

double TriangleMesh::umbrella(const std::vector<double>& values, std::vector<double>* laplacian,
                              std::vector<double>* halfGradient) const {
  if (values.size() != vertexCount_) throw std::invalid_argument("umbrella values need one per vertex");
  for (double value : values)
    if (!std::isfinite(value)) throw std::invalid_argument("umbrella values must be finite");
  std::vector<double> lap(vertexCount_);
  double smoothness = 0.0;
  for (std::size_t i = 0; i < vertexCount_; ++i) {
    const auto& nb = neighbors_[i];
    double mean = 0.0;
    for (std::size_t j : nb) mean += values[j];
    lap[i] = values[i] - mean / static_cast<double>(nb.size());
    smoothness += lap[i] * lap[i];
  }
  if (halfGradient) {
    halfGradient->assign(vertexCount_, 0.0);
    for (std::size_t i = 0; i < vertexCount_; ++i) {
      double g = lap[i];
      for (std::size_t j : neighbors_[i]) g -= lap[j] / static_cast<double>(neighbors_[j].size());
      (*halfGradient)[i] = g;
    }
  }
  if (laplacian) *laplacian = std::move(lap);
  return smoothness;
}

TriangleMesh::Measures TriangleMesh::measure(const std::vector<double>& coordinates,
                                             std::vector<double>* volumeGradient,
                                             std::vector<double>* areaGradient) const {
  if (coordinates.size() != coordinateCount())
    throw std::invalid_argument("mesh coordinates have the wrong length");
  for (double value : coordinates)
    if (!std::isfinite(value)) throw std::invalid_argument("mesh coordinates must be finite");
  const bool isRadial = radial();
  auto position = [&](std::size_t i) -> Vec {
    if (isRadial) {
      const auto& d = directions_[i];
      const double r = coordinates[i];
      return {d[0] * r, d[1] * r, d[2] * r};
    }
    return {coordinates[3 * i], coordinates[3 * i + 1], coordinates[3 * i + 2]};
  };
  if (volumeGradient) volumeGradient->assign(coordinateCount(), 0.0);
  if (areaGradient) areaGradient->assign(coordinateCount(), 0.0);
  Measures out;
  for (const auto& f : faces_) {
    const Vec a = position(f[0]), b = position(f[1]), c = position(f[2]);
    const Vec bc = cross(b, c), ca = cross(c, a), ab = cross(a, b);
    out.volume += dot(a, bc) / 6.0;
    const Vec nrm = cross(minus(b, a), minus(c, a));
    const double nlen = trech_dmath_hypot(trech_dmath_hypot(nrm[0], nrm[1]), nrm[2]);
    out.area += 0.5 * nlen;
    if (volumeGradient) {
      // dV/dp_a = (b x c) / 6, cyclic in (a, b, c).
      const Vec* grads[3] = {&bc, &ca, &ab};
      for (std::size_t k = 0; k < 3; ++k) {
        const std::size_t i = f[k];
        if (isRadial) {
          (*volumeGradient)[i] += dot(directions_[i], *grads[k]) / 6.0;
        } else {
          for (std::size_t d = 0; d < 3; ++d) (*volumeGradient)[3 * i + d] += (*grads[k])[d] / 6.0;
        }
      }
    }
    if (areaGradient && nlen > 1e-12) {
      // dA/dp_a = 1/2 (b - c) x n_hat, cyclic in (a, b, c).
      const Vec nh = {nrm[0] / nlen, nrm[1] / nlen, nrm[2] / nlen};
      const Vec* pts[3][2] = {{&b, &c}, {&c, &a}, {&a, &b}};
      for (std::size_t k = 0; k < 3; ++k) {
        const std::size_t i = f[k];
        const Vec g = cross(minus(*pts[k][0], *pts[k][1]), nh);
        if (isRadial) {
          (*areaGradient)[i] += 0.5 * dot(directions_[i], g);
        } else {
          for (std::size_t d = 0; d < 3; ++d) (*areaGradient)[3 * i + d] += 0.5 * g[d];
        }
      }
    }
  }
  return out;
}
}  // namespace trech
