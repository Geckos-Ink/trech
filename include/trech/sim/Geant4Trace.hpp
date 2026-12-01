#pragma once

// Geant4 side of the engine trace (trech/core/Trace.hpp): when and how the base of truth was
// simulated. Every function is observation-only: it reads Geant4 state, never changes it, and
// returns at once when the trace is off (one relaxed atomic load).
//
// Categories and levels:
//   geant4        info:  kernel initialized (physics list, threads, materials, world), one
//                        "geometry substitution" per construction issue (the provenance
//                        geometry_resolution issues: fallbacks, skipped volumes, overlaps), run
//                        start (beamOn: events, seed, primary source), run end (tallies).
//                 debug: physics processes per particle, production cuts, every placed volume,
//                        one record per simulated event.
//   geant4_track  trace: one record per track start and end (particle, energy, creator/ending
//                        process, volume, length).
//   geant4_step   trace: one record per step (particle, defining process, volume, deposit, length,
//                        kinetic energy before/after). A hadronic step adds the model that
//                        sampled it, its target nucleus {z, a} and the cross-section data set
//                        that applies there (`model`, `target`, `xs_dataset`); a NoProcess or
//                        process-less step adds `no_process_reason`. Subject to the cap.
// Tallies (summary `tallies`, per batch and per run): geant4.events, geant4.steps_by_process,
// geant4.edep_mev_by_process, geant4.tracks_by_particle, geant4.tracks_by_creator,
// geant4.steps_by_volume, geant4.steps_by_model ("process/model"), geant4.steps_by_xs_dataset
// ("process/data set"), geant4.no_process_steps_by_particle, geant4.geometry_issues (by kind).
// Per-thread counts are flushed at each event end.

#include <string>

class G4Event;
class G4Run;
class G4Step;
class G4Track;
class G4VModularPhysicsList;

namespace trech {
struct TrechConfig;
}

namespace trech::sim {
struct GeometryResolutionReport;
}

namespace trech::sim::g4trace {

// After construction: mirrors each geometry resolution issue as a geant4 record and tally.
void geometryResolved(const GeometryResolutionReport& report);

// After G4RunManager::Initialize(): physics list, threads, geometry, materials, processes, cuts.
void kernelInitialized(const TrechConfig& cfg, const std::string& physicsListName, int threads);
// Master BeginOfRunAction / EndOfRunAction.
void runStarted(const G4Run* run, const TrechConfig& cfg, int events, unsigned long long seed);
void runEnded(const G4Run* run, int eventsProcessed);
// Event and track/step actions (any thread).
void eventStarted(const G4Event* event);
void eventEnded(const G4Event* event, double edepMeV, double steps, double tracks);
void trackStarted(const G4Track* track);
void trackEnded(const G4Track* track);
void step(const G4Step* step);

}  // namespace trech::sim::g4trace
