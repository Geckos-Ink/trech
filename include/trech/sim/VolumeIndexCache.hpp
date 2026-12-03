#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>

namespace trech::sim {

// Per-thread map from a placed volume to the index of the scored volume its name belongs to.
//
// The stepping path asks for the pre-step volume's score index on every step. Hashing the
// volume's name each time costs a string hash; this cache resolves each placement once through
// the name index and then answers by pointer. An unscored placement is cached as -1, so it is
// resolved by name only once too. Repeated placements that share a name share its index.
//
// `clear()` must run whenever the geometry may have been rebuilt (TrechRunAction calls it at
// every run start): a new volume can reuse a freed volume's address, and the cache would then
// answer with the old volume's index.
//
// `Volume` is any type with `GetName()` returning a string (G4VPhysicalVolume in the engine).
template <class Volume>
class VolumeIndexCache {
public:
  using NameIndex = std::unordered_map<std::string, std::size_t>;

  explicit VolumeIndexCache(const NameIndex& names) : names_(names) {}

  // Score index of `volume`, or -1 when it is null, unscored or nothing is scored.
  int lookup(const Volume* volume) {
    if (!volume || names_.empty()) {
      return -1;
    }
    const auto cached = byPlacement_.find(volume);
    if (cached != byPlacement_.end()) {
      return cached->second;
    }
    ++nameLookups_;
    const auto it = names_.find(volume->GetName());
    const int index = it == names_.end() ? -1 : static_cast<int>(it->second);
    byPlacement_.emplace(volume, index);
    return index;
  }

  void clear() { byPlacement_.clear(); }
  // Placements resolved so far (scored and unscored).
  std::size_t cachedPlacements() const { return byPlacement_.size(); }
  // Lookups that went through the name index since construction (cache misses).
  std::size_t nameLookups() const { return nameLookups_; }

private:
  const NameIndex& names_;
  std::unordered_map<const Volume*, int> byPlacement_;
  std::size_t nameLookups_ = 0;
};

} // namespace trech::sim
