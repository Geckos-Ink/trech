#include "trech/core/Config.hpp"
#include "trech/core/Provenance.hpp"

#include <cmath>
#include <iostream>
#include <utility>

namespace {

bool almostEqual(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) < eps;
}

} // namespace

int main() {
  {
    // analytic.stepEnergyBalance (2026-12-02): absent unless true, alone it serializes the block,
    // and it round trips.
    if (trech::configToJsonString(trech::configFromJsonString(R"({"analytic":{"enable":true}})"))
            .find("stepEnergyBalance") != std::string::npos ||
        trech::configToJsonString(trech::TrechConfig{}).find("\"analytic\"") != std::string::npos) {
      std::cerr << "stepEnergyBalance must not change configs that do not ask for it\n";
      return 1;
    }
    const auto balance = trech::configFromJsonString(R"({"analytic":{"stepEnergyBalance":true}})");
    const auto again = trech::configFromJsonString(trech::configToJsonString(balance));
    if (!balance.analytic.stepEnergyBalance || !again.analytic.stepEnergyBalance || !balance.unknownKeys.empty()) {
      std::cerr << "analytic.stepEnergyBalance does not parse or round trip\n";
      return 1;
    }
  }
  {
    const auto legacy = trech::configToJsonString(trech::configFromJsonString(
        R"({"materialProbe":{"enable":true,"materials":["G4_WATER"]}})"));
    if (legacy.find("interactions") != std::string::npos) {
      std::cerr << "Absent interaction requests must not change legacy serialization\n";
      return 1;
    }
    for (const auto& text : {
      R"({"materialProbe":{"interactions":{"particle":"gamma","processes":["phot"],"energiesMeV":[-1]}}})",
      R"({"materialProbe":{"interactions":{"particle":"gamma","processes":[],"energiesMeV":[1]}}})",
      R"({"materialProbe":{"interactions":{"particle":"","processes":["phot"],"energiesMeV":[1]}}})",
      R"({"materialProbe":{"interactions":{"particle":"gamma","processes":[""],"energiesMeV":[1]}}})"
    }) {
      bool rejected = false;
      try { (void)trech::configFromJsonString(text); }
      catch (const std::exception&) { rejected = true; }
      if (!rejected) { std::cerr << "Invalid interaction probe accepted\n"; return 1; }
    }
  }
  trech::TrechConfig cfg;
  cfg.detector.worldSizeMm = 42.0;
  cfg.detector.worldMaterial = "G4_AIR";
  cfg.detector.mediumBoxMm = 21.0;
  cfg.detector.mediumMaterial = "G4_WATER";
  cfg.detector.temperatureK = 285.0;
  cfg.detector.pressureAtm = 0.9;
  cfg.beam.particle = "proton";
  cfg.beam.energyMeV = 7.5;
  cfg.beam.directionX = 0.1;
  cfg.beam.directionY = 0.2;
  cfg.beam.directionZ = 0.3;
  cfg.beam.name = "primary";
  cfg.beam.originXMm = 1.5;
  cfg.beam.originYMm = -2.5;
  cfg.beam.originZMm = 3.5;
  cfg.beam.spotRadiusMm = 4.0;
  cfg.beam.divergenceDeg = 2.5;
  cfg.beam.energySpreadFractional = 0.05;
  cfg.beam.polarization = "linear";
  cfg.beam.polarizationAngleDeg = 35.0;
  cfg.beam.spectrum.push_back({2.0e-6, 0.7});
  cfg.beam.spectrum.push_back({2.5e-6, 0.3});
  cfg.beam.active = true;
  trech::BeamConfig altBeam;
  altBeam.name = "alt";
  altBeam.particle = "gamma";
  altBeam.energyMeV = 2.5;
  altBeam.directionX = -0.1;
  altBeam.directionY = 0.0;
  altBeam.directionZ = 1.0;
  altBeam.originXMm = -3.0;
  altBeam.spotRadiusMm = 0.5;
  altBeam.divergenceDeg = 0.25;
  altBeam.energySpreadFractional = 0.01;
  altBeam.polarization = "unpolarized";
  altBeam.active = false;
  cfg.beams.push_back(cfg.beam);
  cfg.beams.push_back(altBeam);
  cfg.run.nEvents = 17;
  cfg.run.seed = 98765;
  cfg.run.threads = 1;
  cfg.determinism.mode = "predictive";
  cfg.system.enable = true;
  cfg.system.mode = "equilibrium";
  cfg.system.frame = "point_agnostic";
  cfg.system.ensemble = "h2o_cluster";
  cfg.system.volumeMm3 = 1337.0;
  cfg.optics.enable = true;
  cfg.optics.refractiveIndex = 1.4;
  cfg.optics.absorptionLengthMm = 500.0;
  cfg.optics.scatterLengthMm = 250.0;
  trech::OpticsSpectrumPoint spectrumA;
  spectrumA.energyEv = 2.1;
  spectrumA.refractiveIndex = 1.35;
  spectrumA.absorptionLengthMm = 1200.0;
  spectrumA.scatterLengthMm = 800.0;
  cfg.optics.spectrum.push_back(spectrumA);
  trech::OpticsSpectrumPoint spectrumB;
  spectrumB.wavelengthNm = 480.0;
  spectrumB.refractiveIndex = 1.32;
  cfg.optics.spectrum.push_back(spectrumB);
  cfg.chemistry.enable = true;
  cfg.chemistry.model = "dna_water_g4";
  cfg.chemistry.solver = "stubs";
  cfg.nuclear.enable = true;
  trech::NuclearCycleConfig cycle;
  cycle.name = "nitrogen_carbon14_cycle";
  cycle.enable = true;
  cycle.source.symbol = "N";
  cycle.source.material = "G4_N";
  cycle.source.z = 7;
  cycle.source.a = 14;
  cycle.source.phase = "gas";
  cycle.source.densityGcm3 = 0.0012506;
  cycle.target.symbol = "C";
  cycle.target.material = "G4_C";
  cycle.target.z = 6;
  cycle.target.a = 14;
  cycle.target.phase = "solid";
  cycle.target.densityGcm3 = 2.267;
  cycle.forward.name = "n14_neutron_capture";
  cycle.forward.reactants = {{"", 7, 14}, {"neutron", 0, 0}};
  cycle.forward.products = {{"", 6, 14}, {"proton", 0, 0}};
  cycle.backward.name = "c14_beta_decay";
  cycle.backward.halfLifeYears = 5730.0;
  cycle.backward.reactants = {{"", 6, 14}};
  cycle.backward.products = {{"", 7, 14}, {"e-", 0, 0}, {"anti_nu_e", 0, 0}};
  cfg.nuclear.cycles.push_back(cycle);
  cfg.multiscale.enable = true;
  cfg.multiscale.method = "lbm_stub";
  cfg.multiscale.mode = "auto";
  cfg.analytic.enable = true;
  trech::AnalyticCheckConfig beerLambert;
  beerLambert.type = "beer_lambert";
  beerLambert.label = "gamma_check";
  beerLambert.particle = "gamma";
  beerLambert.energyMeV = 0.15;
  beerLambert.material = "G4_WATER";
  beerLambert.pathLengthMm = 40.0;
  beerLambert.toleranceRel = 0.07;
  cfg.analytic.checks.push_back(beerLambert);
  trech::AnalyticCheckConfig compton;
  compton.type = "compton_energy_transfer";
  compton.label = "gamma_662keV_klein_nishina";
  compton.particle = "gamma";
  compton.energyMeV = 0.6617;
  compton.material = "G4_WATER";
  compton.toleranceRel = 0.02;
  cfg.analytic.checks.push_back(compton);
  trech::AnalyticCheckConfig pair;
  pair.type = "pair_fraction";
  pair.label = "gamma_10MeV_pair_fraction";
  pair.particle = "gamma";
  pair.energyMeV = 10.0;
  pair.material = "G4_WATER";
  pair.toleranceRel = 0.06;
  cfg.analytic.checks.push_back(pair);
  trech::AnalyticCheckConfig photonuclear;
  photonuclear.type = "photonuclear_fraction";
  photonuclear.label = "gamma_23MeV_photonuclear_fraction";
  photonuclear.particle = "gamma";
  photonuclear.energyMeV = 23.0;
  photonuclear.material = "G4_WATER";
  photonuclear.toleranceRel = 0.25;
  cfg.analytic.checks.push_back(photonuclear);
  cfg.materialProbe.enable = true;
  cfg.materialProbe.materials.push_back("G4_ADIPOSE_TISSUE_ICRP");
  cfg.materialProbe.materials.push_back("G4_MUSCLE_SKELETAL_ICRP");
  cfg.materialProbe.interactionParticle = "gamma";
  cfg.materialProbe.interactionProcesses = {"phot", "compt", "Rayl"};
  cfg.materialProbe.interactionEnergiesMeV = {0.001, 0.003, 0.03};
  cfg.precision.profile = "high";
  cfg.precision.note = "scenario-mapped axes";
  trech::PrecisionAxisConfig spatialAxis;
  spatialAxis.name = "parcels";
  spatialAxis.role = "spatial";
  spatialAxis.control = "wax_representatives";
  spatialAxis.unit = "parcels";
  spatialAxis.value = 480.0;
  spatialAxis.baselineValue = 240.0;
  cfg.precision.axes.push_back(spatialAxis);
  trech::PrecisionAxisConfig displayAxis;
  displayAxis.name = "surface_grid";
  displayAxis.role = "representation";
  displayAxis.control = "render_surface_grid_mm";
  displayAxis.unit = "mm";
  displayAxis.value = 0.75;
  displayAxis.baselineValue = 1.25;
  displayAxis.representationOnly = true;
  displayAxis.overridden = true;
  cfg.precision.axes.push_back(displayAxis);
  trech::VolumeConfig volume;
  volume.name = "test_tube";
  volume.material = "G4_C";
  volume.shape.type = "tube";
  volume.shape.innerRadiusMm = 0.1;
  volume.shape.outerRadiusMm = 0.5;
  volume.shape.lengthMm = 2.0;
  volume.placement.parent = "medium";
  volume.placement.positionMm.x = 1.0;
  volume.placement.positionMm.y = 2.0;
  volume.placement.positionMm.z = 3.0;
  volume.placement.rotationDeg.x = 10.0;
  volume.placement.rotationDeg.y = 20.0;
  volume.placement.rotationDeg.z = 30.0;
  volume.scoreEdep = true;
  volume.tags = {"probe", "carbon"};
  cfg.geometry.volumes.push_back(volume);
  trech::MaterialConfig brine;
  brine.name = "brine";
  brine.smiles = "Cl[Na]";
  brine.densityGcm3 = 1.02;
  trech::MaterialComponentConfig brineWater;
  brineWater.material = "G4_WATER";
  brineWater.fraction = 0.98;
  brine.components.push_back(brineWater);
  // Element component (no NIST G4_SODIUM_CHLORIDE exists): exercise the
  // element form of MaterialComponentConfig through the round-trip.
  trech::MaterialComponentConfig brineSodium;
  brineSodium.element = "Na";
  brineSodium.fraction = 0.02;
  brine.components.push_back(brineSodium);
  cfg.materials.push_back(brine);
  trech::ModelConfig opticsModel;
  opticsModel.name = "optics_n";
  opticsModel.path = "data/optics_surrogate_ridge.json";
  cfg.models.push_back(opticsModel);
  // opticsModel left unscaled (covers the conditional-serialize path that keeps
  // pre-cascade config hashes byte-identical).
  trech::ModelConfig rateModel;
  rateModel.name = "reaction_rate";
  rateModel.path = "build/dev/reaction_rate.json";
  rateModel.scale = "meso";  // cascade band round-trips
  rateModel.operatorRole = "reaction_state";
  rateModel.requiredContextKeys = {"material.G4_WATER.density_g_per_cm3",
                                   "temperature_k"};
  rateModel.elementKind = "parcel";
  cfg.models.push_back(rateModel);
  cfg.hooks.registered = {"onInit", "onRunStart"};
  cfg.hooks.maxStepCallbacks = 4321;
  cfg.hooks.maxEmitsPerCallback = 12;
  cfg.hooks.maxEmitPayloadBytes = 2048;
  cfg.stratify.enable = true;
  cfg.stratify.edepMeVThreshold = 1.25;
  cfg.stratify.opticalTrackLengthMmThreshold = 12.5;
  cfg.stratify.totalTrackLengthMmThreshold = 33.0;
  cfg.stratify.totalTrackCountThreshold = 7;
  cfg.stratify.totalStepCountThreshold = 99;
  cfg.stratify.opticalPhotonTrackThreshold = 5;
  cfg.stratify.opticalPhotonStepThreshold = 21;
  cfg.stratify.labelPredictable = "steady";
  cfg.stratify.labelExceptional = "spike";
  cfg.stratify.labelUnclassified = "skip";
  cfg.stratify.modelPath = "models/stratify.pt";
  cfg.stratify.dumpFeatures = true;
  cfg.stratify.dumpResimQueue = true;
  cfg.stratify.resimOnLowConfidence = true;
  cfg.stratify.resimOnStarvation = true;
  cfg.stratify.resimOnScaleMismatch = true;
  cfg.lab.enable = true;
  cfg.lab.mode = "realtime";
  cfg.lab.commandSchema = "trech_lab_command_v1";
  cfg.lab.commandChannel = "stdin_jsonl";
  cfg.lab.targetHz = 120;
  cfg.lab.roundsPerTick = 17;
  cfg.lab.minRoundsPerTick = 2;
  cfg.lab.maxRoundsPerTick = 400;
  cfg.lab.roundLearningRate = 0.22;

  const std::string json = trech::configToJsonString(cfg);
  const trech::TrechConfig parsed = trech::configFromJsonString(json);
  // Every key the serializer writes is one the parser reads.
  if (!parsed.unknownKeys.empty()) {
    std::cerr << "Serialized keys the parser does not read:";
    for (const auto& key : parsed.unknownKeys) std::cerr << " " << key;
    std::cerr << "\n";
    return 1;
  }

  if (!almostEqual(parsed.detector.worldSizeMm, cfg.detector.worldSizeMm)) {
    std::cerr << "Detector worldSizeMm mismatch\n";
    return 1;
  }
  if (parsed.detector.worldMaterial != cfg.detector.worldMaterial) {
    std::cerr << "Detector worldMaterial mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.detector.mediumBoxMm, cfg.detector.mediumBoxMm)) {
    std::cerr << "Detector mediumBoxMm mismatch\n";
    return 1;
  }
  if (parsed.detector.mediumMaterial != cfg.detector.mediumMaterial) {
    std::cerr << "Detector mediumMaterial mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.detector.temperatureK, cfg.detector.temperatureK)) {
    std::cerr << "Detector temperatureK mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.detector.pressureAtm, cfg.detector.pressureAtm)) {
    std::cerr << "Detector pressureAtm mismatch\n";
    return 1;
  }
  if (parsed.beam.particle != cfg.beam.particle) {
    std::cerr << "Beam particle mismatch\n";
    return 1;
  }
  if (parsed.beam.name != cfg.beam.name) {
    std::cerr << "Beam name mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.beam.energyMeV, cfg.beam.energyMeV)) {
    std::cerr << "Beam energyMeV mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.beam.directionX, cfg.beam.directionX) ||
      !almostEqual(parsed.beam.directionY, cfg.beam.directionY) ||
      !almostEqual(parsed.beam.directionZ, cfg.beam.directionZ)) {
    std::cerr << "Beam direction mismatch\n";
    return 1;
  }
  if (parsed.beam.active != cfg.beam.active) {
    std::cerr << "Beam active mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.beam.originXMm, cfg.beam.originXMm) ||
      !almostEqual(parsed.beam.originYMm, cfg.beam.originYMm) ||
      !almostEqual(parsed.beam.originZMm, cfg.beam.originZMm)) {
    std::cerr << "Beam origin mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.beam.spotRadiusMm, cfg.beam.spotRadiusMm) ||
      !almostEqual(parsed.beam.divergenceDeg, cfg.beam.divergenceDeg) ||
      !almostEqual(parsed.beam.energySpreadFractional,
                   cfg.beam.energySpreadFractional)) {
    std::cerr << "Beam spread mismatch\n";
    return 1;
  }
  if (parsed.beam.polarization != cfg.beam.polarization ||
      !almostEqual(parsed.beam.polarizationAngleDeg,
                   cfg.beam.polarizationAngleDeg)) {
    std::cerr << "Beam polarization mismatch\n";
    return 1;
  }
  if (parsed.beam.spectrum.size() != cfg.beam.spectrum.size()) {
    std::cerr << "Beam spectrum size mismatch\n";
    return 1;
  }
  for (std::size_t si = 0; si < cfg.beam.spectrum.size(); ++si) {
    if (!almostEqual(parsed.beam.spectrum[si].energyMeV,
                     cfg.beam.spectrum[si].energyMeV) ||
        !almostEqual(parsed.beam.spectrum[si].weight,
                     cfg.beam.spectrum[si].weight)) {
      std::cerr << "Beam spectrum mismatch at index " << si << "\n";
      return 1;
    }
  }
  if (parsed.beams.size() != cfg.beams.size()) {
    std::cerr << "Beams size mismatch\n";
    return 1;
  }
  for (std::size_t idx = 0; idx < cfg.beams.size(); ++idx) {
    const auto& expected = cfg.beams[idx];
    const auto& actual = parsed.beams[idx];
    if (actual.name != expected.name) {
      std::cerr << "Beams name mismatch\n";
      return 1;
    }
    if (actual.particle != expected.particle) {
      std::cerr << "Beams particle mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.energyMeV, expected.energyMeV)) {
      std::cerr << "Beams energyMeV mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.directionX, expected.directionX) ||
        !almostEqual(actual.directionY, expected.directionY) ||
        !almostEqual(actual.directionZ, expected.directionZ)) {
      std::cerr << "Beams direction mismatch\n";
      return 1;
    }
    if (actual.active != expected.active) {
      std::cerr << "Beams active mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.originXMm, expected.originXMm) ||
        !almostEqual(actual.originYMm, expected.originYMm) ||
        !almostEqual(actual.originZMm, expected.originZMm)) {
      std::cerr << "Beams origin mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.spotRadiusMm, expected.spotRadiusMm) ||
        !almostEqual(actual.divergenceDeg, expected.divergenceDeg) ||
        !almostEqual(actual.energySpreadFractional,
                     expected.energySpreadFractional)) {
      std::cerr << "Beams spread mismatch\n";
      return 1;
    }
    if (actual.polarization != expected.polarization ||
        !almostEqual(actual.polarizationAngleDeg,
                     expected.polarizationAngleDeg)) {
      std::cerr << "Beams polarization mismatch\n";
      return 1;
    }
  }
  if (parsed.run.nEvents != cfg.run.nEvents) {
    std::cerr << "Run nEvents mismatch\n";
    return 1;
  }
  if (parsed.run.threads != cfg.run.threads) {
    std::cerr << "Run threads mismatch\n";
    return 1;
  }
  if (parsed.run.seed != cfg.run.seed) {
    std::cerr << "Run seed mismatch\n";
    return 1;
  }
  if (parsed.determinism.mode != cfg.determinism.mode) {
    std::cerr << "Determinism mode mismatch\n";
    return 1;
  }
  if (parsed.system.enable != cfg.system.enable) {
    std::cerr << "System enable mismatch\n";
    return 1;
  }
  if (parsed.system.mode != cfg.system.mode) {
    std::cerr << "System mode mismatch\n";
    return 1;
  }
  if (parsed.system.frame != cfg.system.frame) {
    std::cerr << "System frame mismatch\n";
    return 1;
  }
  if (parsed.system.ensemble != cfg.system.ensemble) {
    std::cerr << "System ensemble mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.system.volumeMm3, cfg.system.volumeMm3)) {
    std::cerr << "System volumeMm3 mismatch\n";
    return 1;
  }
  if (parsed.optics.enable != cfg.optics.enable) {
    std::cerr << "Optics enable mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.optics.refractiveIndex, cfg.optics.refractiveIndex)) {
    std::cerr << "Optics refractiveIndex mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.optics.absorptionLengthMm, cfg.optics.absorptionLengthMm)) {
    std::cerr << "Optics absorptionLengthMm mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.optics.scatterLengthMm, cfg.optics.scatterLengthMm)) {
    std::cerr << "Optics scatterLengthMm mismatch\n";
    return 1;
  }
  if (parsed.optics.spectrum.size() != cfg.optics.spectrum.size()) {
    std::cerr << "Optics spectrum size mismatch\n";
    return 1;
  }
  for (std::size_t idx = 0; idx < cfg.optics.spectrum.size(); ++idx) {
    const auto& expected = cfg.optics.spectrum[idx];
    const auto& actual = parsed.optics.spectrum[idx];
    if (!almostEqual(actual.energyEv, expected.energyEv)) {
      std::cerr << "Optics spectrum energyEv mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.wavelengthNm, expected.wavelengthNm)) {
      std::cerr << "Optics spectrum wavelengthNm mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.refractiveIndex, expected.refractiveIndex)) {
      std::cerr << "Optics spectrum refractiveIndex mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.absorptionLengthMm, expected.absorptionLengthMm)) {
      std::cerr << "Optics spectrum absorptionLengthMm mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.scatterLengthMm, expected.scatterLengthMm)) {
      std::cerr << "Optics spectrum scatterLengthMm mismatch\n";
      return 1;
    }
  }
  if (parsed.chemistry.enable != cfg.chemistry.enable) {
    std::cerr << "Chemistry enable mismatch\n";
    return 1;
  }
  if (parsed.chemistry.model != cfg.chemistry.model) {
    std::cerr << "Chemistry model mismatch\n";
    return 1;
  }
  if (parsed.chemistry.solver != cfg.chemistry.solver) {
    std::cerr << "Chemistry solver mismatch\n";
    return 1;
  }
  if (parsed.nuclear.enable != cfg.nuclear.enable) {
    std::cerr << "Nuclear enable mismatch\n";
    return 1;
  }
  if (parsed.nuclear.cycles.size() != cfg.nuclear.cycles.size()) {
    std::cerr << "Nuclear cycles size mismatch\n";
    return 1;
  }
  if (!parsed.nuclear.cycles.empty()) {
    const auto& expected = cfg.nuclear.cycles.front();
    const auto& actual = parsed.nuclear.cycles.front();
    if (actual.name != expected.name || actual.enable != expected.enable) {
      std::cerr << "Nuclear cycle metadata mismatch\n";
      return 1;
    }
    if (actual.source.symbol != expected.source.symbol ||
        actual.source.material != expected.source.material ||
        actual.source.z != expected.source.z || actual.source.a != expected.source.a ||
        actual.source.phase != expected.source.phase ||
        !almostEqual(actual.source.densityGcm3, expected.source.densityGcm3)) {
      std::cerr << "Nuclear cycle source mismatch\n";
      return 1;
    }
    if (actual.target.symbol != expected.target.symbol ||
        actual.target.material != expected.target.material ||
        actual.target.z != expected.target.z || actual.target.a != expected.target.a ||
        actual.target.phase != expected.target.phase ||
        !almostEqual(actual.target.densityGcm3, expected.target.densityGcm3)) {
      std::cerr << "Nuclear cycle target mismatch\n";
      return 1;
    }
    if (actual.forward.name != expected.forward.name ||
        actual.forward.reactants.size() != expected.forward.reactants.size() ||
        actual.forward.products.size() != expected.forward.products.size()) {
      std::cerr << "Nuclear cycle forward mismatch\n";
      return 1;
    }
    if (actual.backward.name != expected.backward.name ||
        !almostEqual(actual.backward.halfLifeYears, expected.backward.halfLifeYears) ||
        actual.backward.reactants.size() != expected.backward.reactants.size() ||
        actual.backward.products.size() != expected.backward.products.size()) {
      std::cerr << "Nuclear cycle backward mismatch\n";
      return 1;
    }
  }
  if (parsed.multiscale.enable != cfg.multiscale.enable) {
    std::cerr << "Multiscale enable mismatch\n";
    return 1;
  }
  if (parsed.multiscale.method != cfg.multiscale.method) {
    std::cerr << "Multiscale method mismatch\n";
    return 1;
  }
  if (parsed.multiscale.mode != cfg.multiscale.mode) {
    std::cerr << "Multiscale mode mismatch\n";
    return 1;
  }
  if (parsed.geometry.volumes.size() != cfg.geometry.volumes.size()) {
    std::cerr << "Geometry volume count mismatch\n";
    return 1;
  }
  if (!parsed.geometry.volumes.empty()) {
    const auto& expected = cfg.geometry.volumes.front();
    const auto& actual = parsed.geometry.volumes.front();
    if (actual.name != expected.name) {
      std::cerr << "Geometry volume name mismatch\n";
      return 1;
    }
    if (actual.material != expected.material) {
      std::cerr << "Geometry volume material mismatch\n";
      return 1;
    }
    if (actual.shape.type != expected.shape.type) {
      std::cerr << "Geometry volume shape type mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.shape.innerRadiusMm, expected.shape.innerRadiusMm) ||
        !almostEqual(actual.shape.outerRadiusMm, expected.shape.outerRadiusMm) ||
        !almostEqual(actual.shape.lengthMm, expected.shape.lengthMm)) {
      std::cerr << "Geometry volume shape mismatch\n";
      return 1;
    }
    if (actual.placement.parent != expected.placement.parent) {
      std::cerr << "Geometry volume parent mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.placement.positionMm.x, expected.placement.positionMm.x) ||
        !almostEqual(actual.placement.positionMm.y, expected.placement.positionMm.y) ||
        !almostEqual(actual.placement.positionMm.z, expected.placement.positionMm.z)) {
      std::cerr << "Geometry volume position mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.placement.rotationDeg.x, expected.placement.rotationDeg.x) ||
        !almostEqual(actual.placement.rotationDeg.y, expected.placement.rotationDeg.y) ||
        !almostEqual(actual.placement.rotationDeg.z, expected.placement.rotationDeg.z)) {
      std::cerr << "Geometry volume rotation mismatch\n";
      return 1;
    }
    if (actual.scoreEdep != expected.scoreEdep) {
      std::cerr << "Geometry volume scoreEdep mismatch\n";
      return 1;
    }
    if (actual.tags != expected.tags) {
      std::cerr << "Geometry volume tags mismatch\n";
      return 1;
    }
  }
  if (parsed.materials.size() != cfg.materials.size()) {
    std::cerr << "Materials size mismatch\n";
    return 1;
  }
  if (!parsed.materials.empty()) {
    const auto& expected = cfg.materials.front();
    const auto& actual = parsed.materials.front();
    if (actual.name != expected.name) {
      std::cerr << "Material name mismatch\n";
      return 1;
    }
    if (actual.smiles != expected.smiles) {
      std::cerr << "Material smiles mismatch\n";
      return 1;
    }
    if (!almostEqual(actual.densityGcm3, expected.densityGcm3)) {
      std::cerr << "Material density mismatch\n";
      return 1;
    }
    if (actual.components.size() != expected.components.size()) {
      std::cerr << "Material components size mismatch\n";
      return 1;
    }
    for (std::size_t ci = 0; ci < actual.components.size(); ++ci) {
      if (actual.components[ci].material != expected.components[ci].material ||
          actual.components[ci].element != expected.components[ci].element ||
          !almostEqual(actual.components[ci].fraction,
                       expected.components[ci].fraction)) {
        std::cerr << "Material components mismatch at index " << ci << "\n";
        return 1;
      }
    }
  }
  if (parsed.models.size() != cfg.models.size()) {
    std::cerr << "Models size mismatch\n";
    return 1;
  }
  for (std::size_t mi = 0; mi < parsed.models.size(); ++mi) {
    if (parsed.models[mi].name != cfg.models[mi].name ||
        parsed.models[mi].path != cfg.models[mi].path ||
        parsed.models[mi].scale != cfg.models[mi].scale ||
        parsed.models[mi].operatorRole != cfg.models[mi].operatorRole ||
        parsed.models[mi].requiredContextKeys !=
            cfg.models[mi].requiredContextKeys ||
        parsed.models[mi].elementKind != cfg.models[mi].elementKind) {
      std::cerr << "Model mismatch at index " << mi << "\n";
      return 1;
    }
  }
  if (parsed.hooks.registered != cfg.hooks.registered) {
    std::cerr << "Hooks registered mismatch\n";
    return 1;
  }
  if (parsed.hooks.maxStepCallbacks != cfg.hooks.maxStepCallbacks) {
    std::cerr << "Hooks maxStepCallbacks mismatch\n";
    return 1;
  }
  {
    // Beam vectors accept [x, y, z] and {x, y, z}; a wrong-typed entry is a
    // parse error naming the beam and field, other beam type errors keep the
    // library message behind the location.
    const auto ok = trech::configFromJsonString(
        R"({"beam":{"direction":{"x":0,"y":1,"z":0},"originMm":[1,2,3]},)"
        R"("beams":[{"name":"a","direction":[0,0,1]},{"name":"b","originMm":{"z":-5}}]})");
    if (ok.beam.directionY != 1.0 || ok.beam.originZMm != 3.0 || ok.beams.size() != 2 ||
        ok.beams[1].originZMm != -5.0) {
      std::cerr << "Beam vector forms must parse as before\n";
      return 1;
    }
    const std::pair<const char*, const char*> badBeams[] = {
        {R"({"beam":{"direction":[0,"1",0]}})", "beam.direction[1] must be a number"},
        {R"({"beams":[{"name":"a"},{"name":"probe","originMm":{"x":0,"y":0,"z":true}}]})",
         "beams[1] ('probe').originMm.z must be a number"},
        {R"({"beams":{"direction":[null,0,1]}})", "beams.direction[0] must be a number"},
    };
    for (const auto& [json, message] : badBeams) {
      std::string what;
      try {
        trech::configFromJsonString(json);
      } catch (const std::invalid_argument& e) {
        what = e.what();
      }
      if (what != message) {
        std::cerr << "Expected '" << message << "', got '" << what << "'\n";
        return 1;
      }
    }
    // Scalar fields of every typed block are named too (2026-11-15): the
    // location of each nesting level joins the field path, and blocks whose
    // fields are not yet typed keep the library message behind the block name.
    const std::pair<const char*, const char*> badFields[] = {
        {R"({"beam":{"energyMeV":"1"}})", "beam.energyMeV must be a number"},
        {R"({"beams":[{"name":"p","spread":{"divergenceDeg":"2"}}]})",
         "beams[0] ('p').spread.divergenceDeg must be a number"},
        {R"({"beam":{"polarization":{"mode":1}}})", "beam.polarization.mode must be a string"},
        {R"({"beam":{"spectrum":[{"energyEv":2},{"weight":"x"}]}})",
         "beam.spectrum[1].weight must be a number"},
        {R"({"beam":{"active":1}})", "beam.active must be a boolean"},
        {R"({"environment":{"worldSizeMm":"500"}})", "environment.worldSizeMm must be a number"},
        {R"({"medium":{"mediumMaterial":7}})", "medium.mediumMaterial must be a string"},
        {R"({"run":{"nEvents":"10"}})", "run.nEvents must be an integer"},
        {R"({"run":{"threads":true}})", "run.threads must be an integer"},
        {R"({"physics":{"list":["QBBC"]}})", "physics.list must be a string"},
        {R"({"determinism":{"mode":0}})", "determinism.mode must be a string"},
        {R"({"system":{"enable":"yes"}})", "system.enable must be a boolean"},
        {R"({"optics":{"refractiveIndex":"1.33"}})", "optics.refractiveIndex must be a number"},
        {R"({"optics":{"spectrum":[[2.0,1.33],[3.0,"1.34"]]}})",
         "optics.spectrum[1][1] must be a number"},
        {R"({"optics":{"spectrum":{"wavelengthNm":"500"}}})",
         "optics.spectrum.wavelengthNm must be a number"},
        {R"({"optics":{"derive":{"nEnergyBins":"64"}}})", "optics.derive.nEnergyBins must be an integer"},
        {R"({"opticsDerive":{"validate":{"references":[{"material":"G4_WATER"},{"energyEv":"2"}]}}})",
         "opticsDerive.validate.references[1].energyEv must be a number"},
        {R"({"viz":{"maxTrajectories":"5"}})", "viz.maxTrajectories must be an integer"},
        {R"({"chemistry":{"model":false}})", "chemistry.model must be a string"},
    };
    for (const auto& [json, message] : badFields) {
      std::string what;
      try {
        trech::configFromJsonString(json);
      } catch (const std::invalid_argument& e) {
        what = e.what();
      }
      if (what != message) {
        std::cerr << "Expected '" << message << "', got '" << what << "'\n";
        return 1;
      }
    }
    // The remaining blocks are typed too (2026-11-15, second pass), including
    // string lists, integer limits and flags that used to be silently ignored.
    const std::pair<const char*, const char*> badBlocks[] = {
        {R"({"stratify":{"enable":"yes"}})", "stratify.enable must be a boolean"},
        {R"({"stratify":{"edepMeVThreshold":"0.5"}})", "stratify.edepMeVThreshold must be a number"},
        {R"({"models":[{"name":"m","path":3}]})", "models[0] ('m').path must be a string"},
        {R"({"models":[{"name":"m","path":"m.json","registry":"m@v1"}]})",
         "models[0] ('m').registry must be an object"},
        {R"({"models":{"name":"m","required_context_keys":["a",2]}})",
         "models.required_context_keys[1] must be a string"},
        {R"({"materials":[{"name":"w","densityGcm3":"1"}]})",
         "materials[0] ('w').densityGcm3 must be a number"},
        {R"({"materials":[{"name":"w","components":[{"element":"H"},{"element":8}]}]})",
         "materials[0] ('w').components[1].element must be a string"},
        {R"({"nuclear":{"cycles":[{"name":"c","source":{"z":"6"}}]}})",
         "nuclear.cycles[0] ('c').source.z must be an integer"},
        {R"({"nuclear":{"cycles":{"forward":{"reactants":[{"particle":"n"},{"a":true}]}}}})",
         "nuclear.cycles.forward.reactants[1].a must be an integer"},
        {R"({"multiscale":{"method":1}})", "multiscale.method must be a string"},
        {R"({"analytic":{"checks":[{"type":"beer_lambert","energyMeV":"0.1"}]}})",
         "analytic.checks[0].energyMeV must be a number"},
        {R"({"precision":{"profile":3}})", "precision.profile must be a string"},
        {R"({"precision":{"axes":[{"name":"dt","value":"1"}]}})",
         "precision.axes[0] ('dt').value must be a number"},
        {R"({"materialProbe":{"includeIsotopes":1}})", "materialProbe.includeIsotopes must be a boolean"},
        {R"({"materialProbe":{"materials":["G4_WATER",null]}})",
         "materialProbe.materials[1] must be a string"},
        {R"({"materialProbe":{"interactions":{"particle":"gamma","processes":["compt"],"energiesMeV":[1,"2"]}}})",
         "materialProbe.interactions.energiesMeV[1] must be a number"},
        {R"({"hooks":{"maxStepCallbacks":2.5}})", "hooks.maxStepCallbacks must be an integer"},
        {R"({"hooks":{"registered":["onStep",1]}})", "hooks.registered[1] must be a string"},
        {R"({"hooks":["onInit",false]})", "hooks[1] must be a string"},
        {R"({"lab":{"targetHz":"60"}})", "lab.targetHz must be an integer"},
        {R"({"lab":{"roundLearningRate":"0.5"}})", "lab.roundLearningRate must be a number"},
        {R"({"determinism":{"predictive":"yes"}})", "determinism.predictive must be a boolean"},
        {R"({"geometry":{"overlapCheck":{"enable":1}}})", "geometry.overlapCheck.enable must be a boolean"},
        {R"({"geometry":{"volumes":[{"name":"v","tags":["a",{}]}]}})",
         "geometry.volumes[0] ('v').tags[1] must be a string"},
        // Object-only blocks and collection entries (2026-11-17): a scalar no
        // longer falls back to the defaults.
        {R"({"run":5})", "run must be an object (got number)"},
        {R"({"run":"fast"})", "run must be an object (got string)"},
        {R"({"environment":[1]})", "environment must be an object (got array)"},
        {R"({"optics":true})", "optics must be an object (got boolean)"},
        {R"({"physics":3})", "physics must be a string or an object (got number)"},
        {R"({"viz":"on"})", "viz must be a boolean or an object (got string)"},
        {R"({"hooks":7})", "hooks must be a string, an array of strings or an object (got number)"},
        {R"({"lab":1})", "lab must be a boolean, a string or an object (got number)"},
        {R"({"beam":{"spread":0.5}})", "beam.spread must be an object (got number)"},
        {R"({"beam":{"polarization":1}})", "beam.polarization must be a string or an object (got number)"},
        {R"({"beams":[{"name":"a"},"b"]})", "beams[1] must be an object (got string)"},
        {R"({"beams":2})", "beams must be an array or an object (got number)"},
        {R"({"materials":[{"name":"w"},3]})", "materials[1] must be an object (got number)"},
        {R"({"models":"m.json"})", "models must be an array or an object (got string)"},
        {R"({"geometry":{"volumes":[{"name":"v","shape":"box"}]}})",
         "geometry.volumes[0] ('v').shape must be an object (got string)"},
        {R"({"geometry":{"volumes":5}})", "geometry.volumes must be an array or an object (got number)"},
        {R"({"nuclear":{"cycles":[true]}})", "nuclear.cycles[0] must be an object (got boolean)"},
        {R"({"nuclear":{"cycles":{"forward":{"reactants":[{"particle":"n"},"p"]}}}})",
         "nuclear.cycles.forward.reactants[1] must be an object (got string)"},
        {R"({"precision":{"axes":3}})", "precision.axes must be an array or an object (got number)"},
        {R"({"analytic":{"checks":[1]}})", "analytic.checks[0] must be an object (got number)"},
        {R"({"optics":{"spectrum":[1.5]}})", "optics.spectrum[0] must be an array or an object (got number)"},
        {R"({"materials":[{"name":"w","components":["H"]}]})",
         "materials[0] ('w').components[0] must be an object (got string)"},
    };
    for (const auto& [json, message] : badBlocks) {
      std::string what;
      try {
        trech::configFromJsonString(json);
      } catch (const std::invalid_argument& e) {
        what = e.what();
      }
      if (what != message) {
        std::cerr << "Expected '" << message << "', got '" << what << "'\n";
        return 1;
      }
    }
    // JSON null still means "unset": a null block keeps its defaults and a
    // null collection entry is skipped.
    {
      const auto unset = trech::configFromJsonString(
          R"({"run":null,"optics":null,"beams":[null,{"name":"a"}],"materials":null,)"
          R"("geometry":{"volumes":[null]}})");
      const trech::TrechConfig defaults;
      if (unset.run.nEvents != defaults.run.nEvents || unset.beams.size() != 1 ||
          !unset.materials.empty() || !unset.geometry.volumes.empty()) {
        std::cerr << "Null blocks/entries must keep defaults or be skipped\n";
        return 1;
      }
    }
    // Accepted list and limit forms still parse.
    const auto lists = trech::configFromJsonString(
        R"({"hooks":{"registered":"onStep","maxStepCallbacks":5,"maxEmits":7},)"
        R"("lab":{"tickHz":30,"eventsPerTick":4},"materialProbe":{"materials":"G4_WATER"},)"
        R"("determinism":{"predictive":true},"precision":"High"})");
    if (lists.hooks.registered != std::vector<std::string>{"onStep"} ||
        lists.hooks.maxStepCallbacks != 5 || lists.hooks.maxEmitsPerCallback != 7 ||
        lists.lab.targetHz != 30 || lists.lab.roundsPerTick != 4 ||
        lists.materialProbe.materials != std::vector<std::string>{"G4_WATER"} ||
        lists.determinism.mode != "predictive" || lists.precision.profile != "high") {
      std::cerr << "Accepted list/limit forms must parse as before\n";
      return 1;
    }
    // Fully located range errors pass through unchanged.
    std::string what;
    try {
      trech::configFromJsonString(R"({"run":{"timeBudgetSeconds":-1}})");
    } catch (const std::exception& e) {
      what = e.what();
    }
    if (what != "run.timeBudgetSeconds must be finite and non-negative") {
      std::cerr << "Range errors must keep their message, got '" << what << "'\n";
      return 1;
    }
    // Integer fields no longer truncate floats, wrap negatives into unsigned
    // fields or overflow their C++ type (2026-11-16).
    const std::pair<const char*, const char*> badIntegers[] = {
        {R"({"run":{"nEvents":2.5}})", "run.nEvents must be an integer"},
        {R"({"run":{"nEvents":10.0}})", "run.nEvents must be an integer"},
        {R"({"run":{"seed":-1}})", "run.seed must be a non-negative integer"},
        {R"({"run":{"seed":1.5}})", "run.seed must be an integer"},
        {R"({"run":{"nEvents":3000000000}})", "run.nEvents is out of range"},
        {R"({"run":{"threads":-3000000000}})", "run.threads is out of range"},
        {R"({"optics":{"derive":{"nEnergyBins":64.5}}})", "optics.derive.nEnergyBins must be an integer"},
        {R"({"lab":{"minRoundsPerTick":1.5}})", "lab.minRoundsPerTick must be an integer"},
        {R"({"viz":{"sampleEveryNth":0.5}})", "viz.sampleEveryNth must be an integer"},
        {R"({"geometry":{"overlapCheck":{"samplesPerVolume":10.5}}})",
         "geometry.overlapCheck.samplesPerVolume must be an integer in [1, 1000000]"},
    };
    for (const auto& [json, message] : badIntegers) {
      std::string bad;
      try {
        trech::configFromJsonString(json);
      } catch (const std::invalid_argument& e) {
        bad = e.what();
      }
      if (bad != message) {
        std::cerr << "Expected '" << message << "', got '" << bad << "'\n";
        return 1;
      }
    }
    // Integers at the edge of their type still parse, signed or unsigned.
    const auto edges = trech::configFromJsonString(
        R"({"run":{"nEvents":2147483647,"seed":18446744073709551615,"threads":-1}})");
    if (edges.run.nEvents != 2147483647 || edges.run.seed != 18446744073709551615ULL ||
        edges.run.threads != -1) {
      std::cerr << "Integer fields must accept every value of their type\n";
      return 1;
    }
    // Numeric forms accepted before still parse (integers into doubles).
    const auto numbers = trech::configFromJsonString(
        R"({"run":{"nEvents":12,"seed":7},"environment":{"worldSizeMm":500},)"
        R"("optics":{"spectrum":[[2,1.33]]},"beam":{"energyMeV":1}})");
    if (numbers.run.nEvents != 12 || numbers.detector.worldSizeMm != 500.0 ||
        numbers.optics.spectrum.size() != 1 || numbers.beam.energyMeV != 1.0) {
      std::cerr << "Integer-valued numbers must parse as before\n";
      return 1;
    }
  }
  {
    // hooks.maxTrackCallbacks is serialized only when non-default, so configs
    // with registered hooks keep their canonical bytes (and config hashes).
    if (trech::configToJsonString(cfg).find("maxTrackCallbacks") != std::string::npos) {
      std::cerr << "Default hooks.maxTrackCallbacks must not be serialized\n";
      return 1;
    }
    trech::TrechConfig tracked = cfg;
    tracked.hooks.maxTrackCallbacks = 250;
    const auto back = trech::configFromJsonString(trech::configToJsonString(tracked));
    if (back.hooks.maxTrackCallbacks != 250) {
      std::cerr << "Hooks maxTrackCallbacks round-trip mismatch\n";
      return 1;
    }
    const auto clamped = trech::configFromJsonString(
        R"({"hooks":{"registered":["onTrackEnd"],"maxTrackCallbacks":-5}})");
    if (clamped.hooks.maxTrackCallbacks != 0) {
      std::cerr << "Negative hooks.maxTrackCallbacks must clamp to 0\n";
      return 1;
    }
  }
  if (parsed.hooks.maxEmitsPerCallback != cfg.hooks.maxEmitsPerCallback) {
    std::cerr << "Hooks maxEmitsPerCallback mismatch\n";
    return 1;
  }
  if (parsed.hooks.maxEmitPayloadBytes != cfg.hooks.maxEmitPayloadBytes) {
    std::cerr << "Hooks maxEmitPayloadBytes mismatch\n";
    return 1;
  }
  if (parsed.stratify.enable != cfg.stratify.enable) {
    std::cerr << "Stratify enable mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.stratify.edepMeVThreshold, cfg.stratify.edepMeVThreshold)) {
    std::cerr << "Stratify edepMeVThreshold mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.stratify.opticalTrackLengthMmThreshold,
                   cfg.stratify.opticalTrackLengthMmThreshold)) {
    std::cerr << "Stratify opticalTrackLengthMmThreshold mismatch\n";
    return 1;
  }
  if (!almostEqual(parsed.stratify.totalTrackLengthMmThreshold,
                   cfg.stratify.totalTrackLengthMmThreshold)) {
    std::cerr << "Stratify totalTrackLengthMmThreshold mismatch\n";
    return 1;
  }
  if (parsed.stratify.totalTrackCountThreshold != cfg.stratify.totalTrackCountThreshold) {
    std::cerr << "Stratify totalTrackCountThreshold mismatch\n";
    return 1;
  }
  if (parsed.stratify.totalStepCountThreshold != cfg.stratify.totalStepCountThreshold) {
    std::cerr << "Stratify totalStepCountThreshold mismatch\n";
    return 1;
  }
  if (parsed.stratify.opticalPhotonTrackThreshold != cfg.stratify.opticalPhotonTrackThreshold) {
    std::cerr << "Stratify opticalPhotonTrackThreshold mismatch\n";
    return 1;
  }
  if (parsed.stratify.opticalPhotonStepThreshold != cfg.stratify.opticalPhotonStepThreshold) {
    std::cerr << "Stratify opticalPhotonStepThreshold mismatch\n";
    return 1;
  }
  if (parsed.stratify.labelPredictable != cfg.stratify.labelPredictable) {
    std::cerr << "Stratify labelPredictable mismatch\n";
    return 1;
  }
  if (parsed.stratify.labelExceptional != cfg.stratify.labelExceptional) {
    std::cerr << "Stratify labelExceptional mismatch\n";
    return 1;
  }
  if (parsed.stratify.labelUnclassified != cfg.stratify.labelUnclassified) {
    std::cerr << "Stratify labelUnclassified mismatch\n";
    return 1;
  }
  if (parsed.stratify.modelPath != cfg.stratify.modelPath) {
    std::cerr << "Stratify modelPath mismatch\n";
    return 1;
  }
  if (parsed.stratify.dumpFeatures != cfg.stratify.dumpFeatures) {
    std::cerr << "Stratify dumpFeatures mismatch\n";
    return 1;
  }
  if (parsed.stratify.dumpResimQueue != cfg.stratify.dumpResimQueue) {
    std::cerr << "Stratify dumpResimQueue mismatch\n";
    return 1;
  }
  if (parsed.stratify.resimOnLowConfidence != cfg.stratify.resimOnLowConfidence) {
    std::cerr << "Stratify resimOnLowConfidence mismatch\n";
    return 1;
  }
  if (parsed.stratify.resimOnStarvation != cfg.stratify.resimOnStarvation ||
      parsed.stratify.resimOnScaleMismatch != cfg.stratify.resimOnScaleMismatch) {
    std::cerr << "Stratify starvation/scale-mismatch resim policy mismatch\n";
    return 1;
  }
  // resimOnLowConfidence is conditionally serialized: present when true, ABSENT
  // when default (false) so existing scenarios' config hashes stay byte-stable.
  {
    trech::TrechConfig on;
    on.stratify.resimOnLowConfidence = true;
    const std::string onJson = trech::configToJsonString(on);
    if (onJson.find("resimOnLowConfidence") == std::string::npos) {
      std::cerr << "resimOnLowConfidence should serialize when true\n";
      return 1;
    }
    trech::TrechConfig off;  // default false
    const std::string offJson = trech::configToJsonString(off);
    if (offJson.find("resimOnLowConfidence") != std::string::npos) {
      std::cerr << "resimOnLowConfidence should be ABSENT when default (false)\n";
      return 1;
    }
  }
  // The independent density and scale policies preserve the existing config
  // bytes/hash when absent or explicitly false, and round-trip independently.
  {
    const std::string legacyJson = trech::configToJsonString(trech::TrechConfig{});
    for (const char* policy : {"resimOnStarvation", "resimOnScaleMismatch"}) {
      if (legacyJson.find(policy) != std::string::npos) {
        std::cerr << policy << " should be absent by default\n";
        return 1;
      }
      const std::string falseInput = std::string("{\"stratify\":{\"") + policy + "\":false}}";
      const auto off = trech::configFromJsonString(falseInput);
      const std::string offJson = trech::configToJsonString(off);
      if (offJson != legacyJson || trech::hashConfigJson(offJson) != trech::hashConfigJson(legacyJson)) {
        std::cerr << policy << " false should preserve legacy config bytes/hash\n";
        return 1;
      }
      const std::string trueInput = std::string("{\"stratify\":{\"") + policy + "\":true}}";
      const auto on = trech::configFromJsonString(trueInput);
      const std::string onJson = trech::configToJsonString(on);
      if (onJson.find(std::string("\"") + policy + "\":true") == std::string::npos ||
          trech::configToJsonString(trech::configFromJsonString(onJson)) != onJson ||
          on.stratify.resimOnLowConfidence ||
          on.stratify.resimOnStarvation != (std::string(policy) == "resimOnStarvation") ||
          on.stratify.resimOnScaleMismatch != (std::string(policy) == "resimOnScaleMismatch")) {
        std::cerr << policy << " should serialize and round-trip independently\n";
        return 1;
      }
    }
  }
  if (parsed.lab.enable != cfg.lab.enable) {
    std::cerr << "Lab enable mismatch\n";
    return 1;
  }
  if (parsed.lab.mode != cfg.lab.mode) {
    std::cerr << "Lab mode mismatch\n";
    return 1;
  }
  if (parsed.lab.commandSchema != cfg.lab.commandSchema) {
    std::cerr << "Lab commandSchema mismatch\n";
    return 1;
  }
  if (parsed.lab.commandChannel != cfg.lab.commandChannel) {
    std::cerr << "Lab commandChannel mismatch\n";
    return 1;
  }
  if (parsed.lab.targetHz != cfg.lab.targetHz) {
    std::cerr << "Lab targetHz mismatch\n";
    return 1;
  }
  if (parsed.lab.roundsPerTick != cfg.lab.roundsPerTick ||
      parsed.lab.minRoundsPerTick != cfg.lab.minRoundsPerTick ||
      parsed.lab.maxRoundsPerTick != cfg.lab.maxRoundsPerTick ||
      !almostEqual(parsed.lab.roundLearningRate, cfg.lab.roundLearningRate)) {
    std::cerr << "Lab adaptive-round config mismatch\n";
    return 1;
  }
  if (parsed.analytic.enable != cfg.analytic.enable) {
    std::cerr << "Analytic enable mismatch\n";
    return 1;
  }
  if (parsed.analytic.checks.size() != cfg.analytic.checks.size()) {
    std::cerr << "Analytic check count mismatch\n";
    return 1;
  }
  for (std::size_t i = 0; i < parsed.analytic.checks.size(); ++i) {
    const auto& a = parsed.analytic.checks[i];
    const auto& b = cfg.analytic.checks[i];
    if (a.type != b.type || a.label != b.label || a.particle != b.particle ||
        a.material != b.material || !almostEqual(a.energyMeV, b.energyMeV) ||
        !almostEqual(a.pathLengthMm, b.pathLengthMm) ||
        !almostEqual(a.toleranceRel, b.toleranceRel)) {
      std::cerr << "Analytic check round-trip mismatch\n";
      return 1;
    }
  }

  if (parsed.materialProbe.enable != cfg.materialProbe.enable) {
    std::cerr << "Material-probe enable mismatch\n";
    return 1;
  }
  if (parsed.materialProbe.materials != cfg.materialProbe.materials) {
    std::cerr << "Material-probe materials round-trip mismatch\n";
    return 1;
  }
  if (parsed.materialProbe.interactionParticle != cfg.materialProbe.interactionParticle ||
      parsed.materialProbe.interactionProcesses != cfg.materialProbe.interactionProcesses ||
      parsed.materialProbe.interactionEnergiesMeV != cfg.materialProbe.interactionEnergiesMeV) {
    std::cerr << "Material interaction response round-trip mismatch\n";
    return 1;
  }

  if (parsed.precision.profile != cfg.precision.profile ||
      parsed.precision.note != cfg.precision.note ||
      parsed.precision.axes.size() != cfg.precision.axes.size()) {
    std::cerr << "Precision profile round-trip mismatch\n";
    return 1;
  }
  for (std::size_t i = 0; i < cfg.precision.axes.size(); ++i) {
    const auto& a = parsed.precision.axes[i];
    const auto& b = cfg.precision.axes[i];
    if (a.name != b.name || a.role != b.role || a.control != b.control ||
        a.unit != b.unit || !almostEqual(a.value, b.value) ||
        !almostEqual(a.baselineValue, b.baselineValue) ||
        a.representationOnly != b.representationOnly ||
        a.overridden != b.overridden) {
      std::cerr << "Precision axis round-trip mismatch\n";
      return 1;
    }
  }

  // Conditional serialization: a scenario that declares no precision profile
  // must not gain a `precision` block (its config hash has to stay identical).
  const trech::TrechConfig bare;
  if (trech::configToJsonString(bare).find("\"precision\"") != std::string::npos) {
    std::cerr << "Default config must not serialize a precision block\n";
    return 1;
  }
  if (trech::configToJsonString(bare).find("\"physics\"") != std::string::npos) {
    std::cerr << "Default config must not serialize a physics block\n";
    return 1;
  }
  // A scenario-selected physics list and decay threshold round-trip; the string
  // shorthand names the list.
  trech::TrechConfig withPhysics;
  withPhysics.physics.list = "QGSP_BIC_HP";
  withPhysics.physics.radioactiveDecayThresholdYears = 1.0e5;
  const trech::TrechConfig physicsBack =
      trech::configFromJsonString(trech::configToJsonString(withPhysics));
  if (physicsBack.physics.list != "QGSP_BIC_HP" ||
      !almostEqual(physicsBack.physics.radioactiveDecayThresholdYears, 1.0e5) ||
      trech::configFromJsonString(R"({"physics": "Shielding"})").physics.list != "Shielding") {
    std::cerr << "Physics selection round-trip mismatch\n";
    return 1;
  }
  // The photonuclear low-energy model edge is unset by default (not serialized),
  // round-trips including the explicit 0 (Bertini everywhere), and a negative
  // value means unset.
  if (bare.physics.gammaNuclearLowEnergyModelLimitMeV >= 0.0) {
    std::cerr << "Default photonuclear LE model limit must be unset\n";
    return 1;
  }
  trech::TrechConfig bertiniEverywhere;
  bertiniEverywhere.physics.gammaNuclearLowEnergyModelLimitMeV = 0.0;
  const std::string bertiniJson = trech::configToJsonString(bertiniEverywhere);
  if (bertiniJson.find("\"gammaNuclearLowEnergyModelLimitMeV\"") == std::string::npos ||
      trech::configFromJsonString(bertiniJson).physics.gammaNuclearLowEnergyModelLimitMeV != 0.0 ||
      trech::configFromJsonString(R"({"physics": {"gammaNuclearLowEnergyModelLimitMeV": -5}})")
              .physics.gammaNuclearLowEnergyModelLimitMeV >= 0.0) {
    std::cerr << "Photonuclear LE model limit round-trip mismatch\n";
    return 1;
  }
  // An unrecognized profile name is recorded as `custom`, never silently
  // presented as a named rung of the ladder; a representation axis is forced
  // representation-only whatever the scenario claimed.
  const trech::TrechConfig oddProfile = trech::configFromJsonString(R"({
    "precision": {
      "profile": "Ludicrous",
      "axes": [{"name": "grid", "role": "representation", "value": 2.0,
                "representationOnly": false}]
    }
  })");
  if (oddProfile.precision.profile != "custom" ||
      oddProfile.precision.axes.size() != 1 ||
      !oddProfile.precision.axes.front().representationOnly) {
    std::cerr << "Precision profile normalization mismatch\n";
    return 1;
  }
  const trech::TrechConfig shorthandProfile =
      trech::configFromJsonString(R"({"precision": "PREVIEW"})");
  if (shorthandProfile.precision.profile != "preview") {
    std::cerr << "Precision profile shorthand mismatch\n";
    return 1;
  }

  const std::string compactJson = R"({
    "materials": {
      "name": "water",
      "densityGcm3": 1.0,
      "components": { "material": "G4_WATER", "fraction": 1.0 }
    },
    "geometry": {
      "volumes": {
        "name": "solo_box",
        "material": "water",
        "scoreEdep": true,
        "tags": "sample",
        "shape": { "type": "box", "sizeMm": [1.0, 2.0, 3.0] },
        "placement": {
          "parent": "world",
          "positionMm": [0.0, 0.0, 0.0],
          "rotationDeg": [0.0, 0.0, 0.0]
        }
      }
    },
    "determinism": { "predictive": false },
    "optics": { "spectrum": { "wavelengthNm": 450.0, "refractiveIndex": 1.33 } },
    "hooks": {
      "registered": "onInit",
      "maxStepCallbacks": 12,
      "maxEmitsPerCallback": 3,
      "maxEmitPayloadBytes": 64
    },
    "lab": {
      "enable": true,
      "mode": "realtime",
      "commandSchema": "trech_lab_command_v1",
      "commandChannel": "stdin_jsonl",
      "targetHz": 30,
      "eventsPerTick": 7,
      "minRoundsPerTick": 2,
      "maxRoundsPerTick": 70,
      "roundLearningRate": 0.5
    },
    "nuclear": {
      "enable": true,
      "cycles": {
        "name": "compact_cycle",
        "source": { "symbol": "N", "z": 7, "a": 14 },
        "target": { "symbol": "C", "z": 6, "a": 14 },
        "forward": {
          "reactants": { "z": 7, "a": 14 },
          "products": { "z": 6, "a": 14 }
        }
      }
    }
  })";

  const trech::TrechConfig compact = trech::configFromJsonString(compactJson);
  if (compact.materials.size() != 1) {
    std::cerr << "Compact materials size mismatch\n";
    return 1;
  }
  if (compact.materials.front().components.size() != 1) {
    std::cerr << "Compact material components size mismatch\n";
    return 1;
  }
  if (compact.geometry.volumes.size() != 1) {
    std::cerr << "Compact geometry volumes size mismatch\n";
    return 1;
  }
  if (compact.geometry.volumes.front().tags.size() != 1 ||
      compact.geometry.volumes.front().tags.front() != "sample") {
    std::cerr << "Compact geometry tags mismatch\n";
    return 1;
  }
  if (compact.optics.spectrum.size() != 1) {
    std::cerr << "Compact optics spectrum size mismatch\n";
    return 1;
  }
  if (compact.determinism.mode != "strict") {
    std::cerr << "Compact determinism mode mismatch\n";
    return 1;
  }
  if (compact.hooks.registered.size() != 1 || compact.hooks.registered.front() != "onInit") {
    std::cerr << "Compact hooks registered mismatch\n";
    return 1;
  }
  if (compact.hooks.maxStepCallbacks != 12) {
    std::cerr << "Compact hooks maxStepCallbacks mismatch\n";
    return 1;
  }
  if (compact.hooks.maxEmitsPerCallback != 3) {
    std::cerr << "Compact hooks maxEmitsPerCallback mismatch\n";
    return 1;
  }
  if (compact.hooks.maxEmitPayloadBytes != 64) {
    std::cerr << "Compact hooks maxEmitPayloadBytes mismatch\n";
    return 1;
  }
  if (!compact.lab.enable || compact.lab.mode != "realtime" ||
      compact.lab.commandSchema != "trech_lab_command_v1" ||
      compact.lab.commandChannel != "stdin_jsonl" || compact.lab.targetHz != 30 ||
      compact.lab.roundsPerTick != 7 || compact.lab.minRoundsPerTick != 2 ||
      compact.lab.maxRoundsPerTick != 70 ||
      !almostEqual(compact.lab.roundLearningRate, 0.5)) {
    std::cerr << "Compact lab config mismatch\n";
    return 1;
  }
  if (!compact.nuclear.enable) {
    std::cerr << "Compact nuclear enable mismatch\n";
    return 1;
  }
  if (compact.nuclear.cycles.size() != 1) {
    std::cerr << "Compact nuclear cycles size mismatch\n";
    return 1;
  }
  if (compact.nuclear.cycles.front().forward.reactants.size() != 1 ||
      compact.nuclear.cycles.front().forward.products.size() != 1) {
    std::cerr << "Compact nuclear participant normalization mismatch\n";
    return 1;
  }

  // Beam source variety accepts a nested `spread` object; flat keys override.
  const std::string beamSpreadJson = R"({
    "beam": {
      "particle": "opticalphoton",
      "energyMeV": 2.25e-6,
      "direction": [0.5, 0.0, 0.8660254],
      "originMm": [-75.0, 0.0, -110.0],
      "spread": {
        "spotRadiusMm": 6.0,
        "divergenceDeg": 1.5,
        "energySpreadFractional": 0.04
      },
      "divergenceDeg": 2.0
    }
  })";
  const trech::TrechConfig beamSpread = trech::configFromJsonString(beamSpreadJson);
  if (!almostEqual(beamSpread.beam.originXMm, -75.0) ||
      !almostEqual(beamSpread.beam.originZMm, -110.0)) {
    std::cerr << "Beam spread originMm parse mismatch\n";
    return 1;
  }
  if (!almostEqual(beamSpread.beam.spotRadiusMm, 6.0) ||
      !almostEqual(beamSpread.beam.energySpreadFractional, 0.04)) {
    std::cerr << "Beam spread nested-object parse mismatch\n";
    return 1;
  }
  if (!almostEqual(beamSpread.beam.divergenceDeg, 2.0)) {
    std::cerr << "Beam spread flat-key precedence mismatch\n";
    return 1;
  }

  const std::string environmentAliasJson = R"({
    "environment": {
      "worldSizeMm": 250.0,
      "worldMaterial": "G4_AIR",
      "mediumBoxMm": 125.0,
      "mediumMaterial": "G4_WATER",
      "temperatureK": 300.0,
      "pressureAtm": 1.2
    }
  })";
  const trech::TrechConfig environmentAlias =
      trech::configFromJsonString(environmentAliasJson);
  if (!almostEqual(environmentAlias.detector.worldSizeMm, 250.0) ||
      environmentAlias.detector.worldMaterial != "G4_AIR" ||
      !almostEqual(environmentAlias.detector.mediumBoxMm, 125.0) ||
      environmentAlias.detector.mediumMaterial != "G4_WATER" ||
      !almostEqual(environmentAlias.detector.temperatureK, 300.0) ||
      !almostEqual(environmentAlias.detector.pressureAtm, 1.2)) {
    std::cerr << "Environment alias detector parse mismatch\n";
    return 1;
  }

  const std::string mediumAliasJson = R"({
    "medium": {
      "worldSizeMm": 180.0,
      "worldMaterial": "G4_Galactic",
      "mediumBoxMm": 90.0,
      "mediumMaterial": "G4_WATER"
    }
  })";
  const trech::TrechConfig mediumAlias = trech::configFromJsonString(mediumAliasJson);
  if (!almostEqual(mediumAlias.detector.worldSizeMm, 180.0) ||
      mediumAlias.detector.worldMaterial != "G4_Galactic" ||
      !almostEqual(mediumAlias.detector.mediumBoxMm, 90.0) ||
      mediumAlias.detector.mediumMaterial != "G4_WATER") {
    std::cerr << "Medium alias detector parse mismatch\n";
    return 1;
  }

  const std::string detectorPrecedenceJson = R"({
    "environment": {
      "worldSizeMm": 100.0,
      "worldMaterial": "G4_AIR",
      "mediumBoxMm": 50.0,
      "mediumMaterial": "G4_WATER"
    },
    "detector": {
      "worldSizeMm": 75.0,
      "worldMaterial": "G4_Galactic",
      "mediumBoxMm": 25.0,
      "mediumMaterial": "G4_POLYSTYRENE"
    }
  })";
  const trech::TrechConfig detectorPrecedence =
      trech::configFromJsonString(detectorPrecedenceJson);
  if (!almostEqual(detectorPrecedence.detector.worldSizeMm, 75.0) ||
      detectorPrecedence.detector.worldMaterial != "G4_Galactic" ||
      !almostEqual(detectorPrecedence.detector.mediumBoxMm, 25.0) ||
      detectorPrecedence.detector.mediumMaterial != "G4_POLYSTYRENE") {
    std::cerr << "Detector precedence mismatch\n";
    return 1;
  }

  {
    // Keys the parser never reads are reported by dotted path (2026-11-15);
    // free-form blocks and hook toggles are not judged, and nothing is serialized.
    const auto odd = trech::configFromJsonString(
        R"({"optics":{"refractivIndex":1.3,"enable":true},"ui":{"panel":"left"},)"
        R"("geometry":{"volumes":[{"name":"a"},{"name":"b","colour":"red","shape":{"type":"box","radius":2}}]},)"
        R"("beam":{"positionMm":[0,0,-5]},"hooks":{"onStep":true,"onRunEnd":false,"inputs":{"anything":{"x":1}}},)"
        R"("models":[{"name":"m","path":"p.json","scale":"nano","note":"x"}]})");
    const std::vector<std::string> expected = {
        "beam.positionMm", "geometry.volumes[1].colour", "geometry.volumes[1].shape.radius",
        "models[0].note", "optics.refractivIndex", "ui"};
    if (odd.unknownKeys != expected) {
      std::cerr << "Unexpected unknown keys:";
      for (const auto& key : odd.unknownKeys) std::cerr << " " << key;
      std::cerr << "\n";
      return 1;
    }
    std::string strictWhat;
    try {
      trech::requireNoUnknownConfigKeys(odd);
    } catch (const std::invalid_argument& e) {
      strictWhat = e.what();
    }
    if (strictWhat != "--strict-config: config has 6 key(s) the engine never reads: "
                      "beam.positionMm, geometry.volumes[1].colour, "
                      "geometry.volumes[1].shape.radius, models[0].note, "
                      "optics.refractivIndex, ui") {
      std::cerr << "Unexpected strict-config message: '" << strictWhat << "'\n";
      return 1;
    }
    trech::requireNoUnknownConfigKeys(trech::configFromJsonString(R"({"run":{"nEvents":1}})"));
    if (odd.hooks.registered != std::vector<std::string>{"onStep"}) {
      std::cerr << "Hook toggles must still register\n";
      return 1;
    }
    if (trech::configToJsonString(odd).find("unknown") != std::string::npos ||
        trech::configToJsonString(odd).find("refractivIndex") != std::string::npos) {
      std::cerr << "Unknown keys must not be serialized\n";
      return 1;
    }
    // Aliases and shorthands are known keys.
    const auto aliases = trech::configFromJsonString(
        R"({"environment":{"waterBoxMm":5,"waterMaterial":"G4_WATER"},"opticsDerive":true,)"
        R"("hooks":{"maxStepRecords":3,"maxEmitsPerCall":2,"maxPayloadBytes":9},)"
        R"("lab":{"tickHz":5,"eventsPerTick":2},"beam":{"spread":{"divergenceDeg":1}}})");
    if (!aliases.unknownKeys.empty()) {
      std::cerr << "Aliases must not be reported as unknown: " << aliases.unknownKeys.front() << "\n";
      return 1;
    }
    // TRECH_ML.modelEntry()'s registry annotation is accepted (strict configs
    // that load a registered checkpoint must run) and never serialized.
    const char* registered =
        R"({"models":[{"name":"m","path":"m.json","registry":{"checkpoint":"m@v1","version":1,)"
        R"("sha256":"ab","fallback":false}}]})";
    const auto withRegistry = trech::configFromJsonString(registered);
    const auto withoutRegistry =
        trech::configFromJsonString(R"({"models":[{"name":"m","path":"m.json"}]})");
    if (!withRegistry.unknownKeys.empty() ||
        trech::configToJsonString(withRegistry) != trech::configToJsonString(withoutRegistry)) {
      std::cerr << "models[].registry must be accepted and leave the config bytes unchanged\n";
      return 1;
    }
  }

  return 0;
}
