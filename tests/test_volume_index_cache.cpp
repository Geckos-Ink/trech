// Direct checks of the per-thread scored-volume lookup the stepping path uses
// (trech::sim::VolumeIndexCache behind TrechRunAction::VolumeScoreIndex), on real Geant4
// placements, plus a timing of pointer lookups against name lookups with many volumes.
#include "trech/core/Config.hpp"
#include "trech/sim/DetectorConstruction.hpp"
#include "trech/sim/VolumeIndexCache.hpp"

#include "G4Box.hh"
#include "G4LogicalVolume.hh"
#include "G4NistManager.hh"
#include "G4PVPlacement.hh"
#include "G4PhysicalVolumeStore.hh"
#include "G4SystemOfUnits.hh"
#include "G4ThreeVector.hh"

#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string& message) {
  if (!ok) throw std::runtime_error(message);
}
using Cache = trech::sim::VolumeIndexCache<G4VPhysicalVolume>;

// Volumes built from a scenario config keep their config names, so the cache resolves every
// scored placement to its config index and every other placement to -1, each by name once.
void configGeometry() {
  auto cfg = trech::configFromJsonString(R"({"detector":{"worldMaterial":"G4_AIR","worldSizeMm":200},
    "geometry":{"volumes":[
      {"name":"slab","material":"G4_WATER","scoreEdep":true,
       "shape":{"type":"box","sizeMm":[20,20,5]},"placement":{"parent":"world","positionMm":[0,0,-30]}},
      {"name":"holder","material":"G4_Al",
       "shape":{"type":"box","sizeMm":[20,20,5]},"placement":{"parent":"world","positionMm":[0,0,0]}},
      {"name":"cell","material":"G4_Si","scoreEdep":true,
       "shape":{"type":"box","sizeMm":[20,20,5]},"placement":{"parent":"world","positionMm":[0,0,30]}}]}})");
  require(cfg.unknownKeys.empty(), "test config has unknown keys");
  Cache::NameIndex names;
  for (const auto& volume : cfg.geometry.volumes) {
    if (volume.scoreEdep && !names.count(volume.name)) {
      const auto index = names.size();
      names[volume.name] = index;
    }
  }
  trech::TrechDetectorConstruction detector(cfg.detector, cfg.optics, cfg.geometry, cfg.materials);
  require(detector.Construct() != nullptr, "detector construction failed");
  Cache cache(names);
  int scored = 0, unscored = 0;
  for (const auto* placement : *G4PhysicalVolumeStore::GetInstance()) {
    const int index = cache.lookup(placement);
    const auto& name = placement->GetName();
    if (name == "slab") require(index == 0, "slab must resolve to score index 0");
    else if (name == "cell") require(index == 1, "cell must resolve to score index 1");
    else require(index == -1, "unscored placement " + name + " resolved to " + std::to_string(index));
    (index >= 0 ? scored : unscored) += 1;
  }
  require(scored == 2 && unscored >= 2, "expected two scored placements and the world and holder unscored");
  const auto misses = cache.nameLookups();
  for (const auto* placement : *G4PhysicalVolumeStore::GetInstance()) cache.lookup(placement);
  require(cache.nameLookups() == misses, "a second pass must answer every placement from the cache");
  require(cache.lookup(nullptr) == -1, "a null volume is unscored");
  std::printf("config geometry: %d scored, %d unscored placements, %zu name lookups\n",
              scored, unscored, misses);
}

// Two placements of one name share an index; a renamed placement keeps its stale index until
// the cache is cleared, which is why TrechRunAction clears it at every run start.
void sharedNamesAndClear() {
  auto* water = G4NistManager::Instance()->FindOrBuildMaterial("G4_WATER");
  auto* box = new G4Box("cache_box", 1 * mm, 1 * mm, 1 * mm);
  auto* logical = new G4LogicalVolume(box, water, "cache_box_lv");
  auto* first = new G4PVPlacement(nullptr, G4ThreeVector(), logical, "dosimeter", nullptr, false, 0);
  auto* second = new G4PVPlacement(nullptr, G4ThreeVector(5 * mm, 0, 0), logical, "dosimeter", nullptr, false, 1);
  auto* other = new G4PVPlacement(nullptr, G4ThreeVector(10 * mm, 0, 0), logical, "spacer", nullptr, false, 0);
  Cache::NameIndex names{{"phantom", 0}, {"dosimeter", 1}};
  Cache cache(names);
  require(cache.lookup(first) == 1 && cache.lookup(second) == 1, "repeated placements share their name's index");
  require(cache.lookup(other) == -1, "an unscored placement is -1");
  require(cache.cachedPlacements() == 3 && cache.nameLookups() == 3, "three placements, three name lookups");
  require(cache.lookup(other) == -1 && cache.nameLookups() == 3, "an unscored placement is cached too");
  other->SetName("phantom");  // stands in for a rebuilt geometry reusing the address
  require(cache.lookup(other) == -1, "the cache keeps a placement's first answer until cleared");
  cache.clear();
  require(cache.cachedPlacements() == 0, "clear empties the cache");
  require(cache.lookup(other) == 0, "after clear the placement resolves by its current name");
  const Cache::NameIndex none;
  Cache empty(none);
  require(empty.lookup(first) == -1 && empty.nameLookups() == 0, "nothing scored answers -1 without a lookup");
}

// Many placements: time the pointer cache against hashing each placement's name.
void manyVolumesTiming() {
  constexpr int kVolumes = 2000;
  constexpr int kPasses = 500;  // 1,000,000 lookups
  auto* water = G4NistManager::Instance()->FindOrBuildMaterial("G4_WATER");
  auto* box = new G4Box("timing_box", 1 * mm, 1 * mm, 1 * mm);
  auto* logical = new G4LogicalVolume(box, water, "timing_box_lv");
  std::vector<const G4VPhysicalVolume*> placements;
  Cache::NameIndex names;
  for (int i = 0; i < kVolumes; ++i) {
    const auto name = "assembly_cell_with_a_long_descriptive_name_" + std::to_string(i);
    placements.push_back(new G4PVPlacement(nullptr, G4ThreeVector(3.0 * i * mm, 0, 0), logical, name,
                                           nullptr, false, 0));
    if (i % 2 == 0) names[name] = names.size();
  }
  Cache cache(names);
  long long checksumCache = 0, checksumName = 0;
  const auto t0 = std::chrono::steady_clock::now();
  for (int pass = 0; pass < kPasses; ++pass)
    for (const auto* placement : placements) checksumCache += cache.lookup(placement);
  const auto t1 = std::chrono::steady_clock::now();
  for (int pass = 0; pass < kPasses; ++pass)
    for (const auto* placement : placements) {
      const auto it = names.find(placement->GetName());
      checksumName += it == names.end() ? -1 : static_cast<int>(it->second);
    }
  const auto t2 = std::chrono::steady_clock::now();
  require(checksumCache == checksumName, "cache and name lookups disagree");
  require(cache.nameLookups() == static_cast<std::size_t>(kVolumes), "each placement is resolved by name once");
  const double lookups = static_cast<double>(kVolumes) * kPasses;
  const double cacheNs = std::chrono::duration<double, std::nano>(t1 - t0).count() / lookups;
  const double nameNs = std::chrono::duration<double, std::nano>(t2 - t1).count() / lookups;
  std::printf("%d placements, %.0f lookups: pointer cache %.1f ns, name hash %.1f ns per lookup\n",
              kVolumes, lookups, cacheNs, nameNs);
}
}  // namespace

int main() {
  try {
    configGeometry();
    sharedNamesAndClear();
    manyVolumesTiming();
    std::printf("scored-volume lookup cache contracts pass\n");
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
  }
}
