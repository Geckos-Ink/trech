// The engine, not the caller, picks the prediction method. Covered here:
//  1. the generic MethodArbiter, domain-free: two methods, each better in its own context
//     domain, and the selection follows the domains;
//  2. FieldEvolution on one declared system graded against two references: the selection
//     follows the evidence (a conducting reference vs a frozen one);
//  3. a method registered later joins the arbitration with no other change and emerges where
//     it is best;
//  4. a method that cannot represent the declared system is excluded with its reason and the
//     arbitration still runs among the others;
//  5. an exported arbiter (with the learned operator's state) restored in a later run: frozen
//     on its own regime it beats learning from scratch and learns nothing; on a held-out
//     exchange regime it falls back to the prior where its evidence never reached and stays
//     near the oracle.
//  6. declared Dirichlet walls: lattice_dirichlet, excluded where no wall is declared, holds
//     the declared faces at their values and emerges against the exact series solution of
//     conduction between two held walls, where the zero-flux lattice cannot follow; the
//     convective lattice and its twin hold the same walls when they are declared.
//  7. the neighbour-set operator on level-dependent conduction: it infers the diffusivity and
//     its level dependence from the observed field, keeps a closed field's total, beats the
//     lattice built on the (wrong) declared diffusivity, and restores frozen on a held-out
//     profile; a system without shared faces excludes it.
#include "trech/ml/FieldEvolution.hpp"
#include "trech/ml/FieldMethods.hpp"
#include "trech/ml/MethodArbiter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using trech::ml::FieldEvolution;

namespace {
int failures = 0;
void check(bool ok, const std::string& message) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message.c_str()); ++failures; }
}

// Independent reference: explicit 1-D slab conduction with the same exchanges.
struct Column {
  std::vector<double> t;
  double dz, kappa;
  void advance(double seconds, double rate, double target) {
    const double dt = 0.2 * dz * dz / kappa;
    for (double done = 0; done < seconds - 1e-12;) {
      const double h = std::min(dt, seconds - done);
      std::vector<double> next = t;
      for (std::size_t c = 0; c < t.size(); ++c) {
        const double below = c ? t[c - 1] : t[c], above = c + 1 < t.size() ? t[c + 1] : t[c];
        next[c] += kappa * h / (dz * dz) * (below - 2 * t[c] + above);
      }
      next[0] += rate * (target - next[0]) * h;
      t = next; done += h;
    }
  }
};

// The reference of the current frame, visible to the test-only method registered in case 3.
const std::vector<double>* gNextReference = nullptr;

class ForesightMethod final : public trech::ml::FieldMethod {
 public:
  ForesightMethod() : FieldMethod("test_foresight") {}
  std::string build(const trech::ml::FieldSystem&, const trech::ml::FieldEvolutionInput&) override { return {}; }
  void advance(const trech::ml::FieldCall& call) override { field_ = gNextReference ? *gNextReference : call.state; }
  std::vector<double> prediction() const override { return field_; }
 private:
  std::vector<double> field_;
};

nlohmann::json run(bool frozenReference, double viscosity, std::vector<double>* reference = nullptr, double rate = 0.2) {
  const int cells = 8;
  const double heightMm = 120, slab = heightMm / cells, kappa = 1e-5, target = 10;
  std::vector<std::array<double, 3>> lo, hi;
  for (int c = 0; c < cells; ++c) { lo.push_back({0, 0, c * slab}); hi.push_back({30, 30, (c + 1) * slab}); }
  trech::ml::FieldRegion region;
  region.shape = "box"; region.sizeMm = {30, 30, heightMm};
  trech::ml::FieldProperties props;
  props.kinematicViscosityM2S = viscosity; props.diffusivityM2S = kappa;  // no gravity: no buoyancy
  trech::ml::FieldEvolutionOptions opt;
  opt.cellMm = 5; opt.minElements = 16; opt.seed = 7;
  FieldEvolution evolution(region, lo, hi, props, std::vector<double>(cells, 0.0), opt);
  Column column{std::vector<double>(cells, 0.0), slab * 1e-3, kappa};
  // Like a scenario, declare at t = 0 with the initial state, then every 2 s.
  for (int frame = 0; frame <= 60; ++frame) {
    if (!frozenReference && frame > 0) column.advance(2.0, rate, target);
    if (reference) { *reference = column.t; gNextReference = reference; }
    trech::ml::FieldEvolutionInput in;
    in.timeS = 2.0 * frame;
    in.rate.assign(cells, 0.0); in.rate[0] = rate;
    in.target.assign(cells, 0.0); in.target[0] = target;
    in.reference = column.t;
    evolution.step(in);
  }
  gNextReference = nullptr;
  return evolution.summary();
}

double share(const nlohmann::json& s, const char* m) { return s.at("methods").at(m).at("selected_share").get<double>(); }
double rmse(const nlohmann::json& s, const char* m) { return s.at("methods").at(m).at("rmse").get<double>(); }

void print(const char* label, const nlohmann::json& s) {
  std::printf("%s: arbitrated %.4f oracle %.4f learned-share %.2f |", label, s.at("arbitrated_rmse").get<double>(),
              s.at("oracle_rmse").get<double>(), s.at("learned_selection_share").get<double>());
  for (const auto& [name, m] : s.at("methods").items())
    if (m.value("available", false))
      std::printf(" %s rmse %.4f share %.2f;", name.c_str(), m.at("rmse").get<double>(), m.at("selected_share").get<double>());
    else
      std::printf(" %s excluded (%s);", name.c_str(), m.at("reason").get<std::string>().c_str());
  std::printf("\n");
  for (const auto& p : s.at("phases")) {
    std::printf("   phase calls %s: arbitrated %.4f oracle %.4f |", p.at("calls").dump().c_str(), p.at("arbitrated_rmse").get<double>(), p.at("oracle_rmse").get<double>());
    for (const auto& [name, m] : p.at("methods").items())
      std::printf(" %s %.4f/%.4f/cov %.2f/sel %.2f", name.c_str(), m.at("rmse").get<double>(), m.at("rmse_common").get<double>(),
                  m.at("coverage").get<double>(), m.at("selected_share").get<double>());
    std::printf("\n");
  }
}

// 1. Domain-free arbitration: method "a" is exact for x < 0 and off by 1 above, "b" the reverse.
void arbiterDomains() {
  trech::ml::MethodArbiterOptions o;
  o.methods = {"a", "b"}; o.features = {"x"}; o.minElements = 16; o.seed = 3; o.fallback = "b";
  trech::ml::MethodArbiter arbiter(o);
  double lateCorrect = 0, lateTotal = 0;
  for (int call = 0; call < 40; ++call) {
    trech::ml::MethodArbiterBatch b;
    b.time = call; b.count = 64;
    for (int i = 0; i < 64; ++i) {
      const double x = -1.0 + 2.0 * ((i * 37 + call * 11) % 64) / 63.0, truth = std::sin(3 * x + call);
      b.features.push_back(x);
      b.predictions.push_back(truth + (x < 0 ? 0.0 : 1.0));
      b.predictions.push_back(truth + (x < 0 ? 1.0 : 0.0));
      b.reference.push_back(truth);
    }
    const auto r = arbiter.step(b);
    if (call >= 30)
      for (int i = 0; i < 64; ++i) {
        lateTotal += 1;
        lateCorrect += (r.selection[static_cast<std::size_t>(i)] == (b.features[static_cast<std::size_t>(i)] < 0 ? 0 : 1)) ? 1 : 0;
      }
  }
  const auto s = arbiter.summary();
  std::printf("arbiter domains: late correct share %.3f arbitrated %.4f best single %.4f\n", lateCorrect / lateTotal,
              s.at("arbitrated_rmse").get<double>(), std::min(rmse(s, "a"), rmse(s, "b")));
  check(lateCorrect / lateTotal > 0.95, "the arbiter did not learn which method wins in which context domain");
  check(s.at("arbitrated_rmse").get<double>() < 0.5 * std::min(rmse(s, "a"), rmse(s, "b")),
        "the arbiter did not beat the best single method on complementary methods");
}
}  // namespace

// 5. A learned field arbiter across runs: run the same declared system on an exchange regime,
// optionally restoring an exported state first. Returns the summary; `exported` receives the
// final state (through text, as a later run reads it).
nlohmann::json runRegime(double rate, double target, const nlohmann::json* warm, bool frozen,
                         nlohmann::json* exported, nlohmann::json* restoredBefore = nullptr) {
  const int cells = 8;
  const double heightMm = 120, slab = heightMm / cells, kappa = 1e-5;
  std::vector<std::array<double, 3>> lo, hi;
  for (int c = 0; c < cells; ++c) { lo.push_back({0, 0, c * slab}); hi.push_back({30, 30, (c + 1) * slab}); }
  trech::ml::FieldRegion region;
  region.shape = "box"; region.sizeMm = {30, 30, heightMm};
  trech::ml::FieldProperties props;
  props.kinematicViscosityM2S = 1e-5; props.diffusivityM2S = kappa;
  trech::ml::FieldEvolutionOptions opt;
  opt.cellMm = 5; opt.minElements = 16; opt.seed = 7;
  FieldEvolution evolution(region, lo, hi, props, std::vector<double>(cells, 0.0), opt);
  if (warm) evolution.restore(*warm, frozen);
  Column column{std::vector<double>(cells, 0.0), slab * 1e-3, kappa};
  for (int frame = 0; frame <= 60; ++frame) {
    if (frame > 0) column.advance(2.0, rate, target);
    trech::ml::FieldEvolutionInput in;
    in.timeS = 2.0 * frame;
    in.rate.assign(cells, 0.0); in.rate[0] = rate;
    in.target.assign(cells, 0.0); in.target[0] = target;
    in.reference = column.t;
    evolution.step(in);
    if (frame == 0 && restoredBefore) *restoredBefore = nlohmann::json::parse(evolution.exportState(true).dump());
  }
  if (exported) *exported = nlohmann::json::parse(evolution.exportState(true).dump());
  return evolution.summary();
}

// 6. Conduction between two held walls: T(z, 0) = 0, T(0, t) = 1, T(L, t) = 0. The exact
// solution is 1 - z/L + sum_n b_n sin(n pi z / L) exp(-kappa (n pi / L)^2 t), b_n = -2 / (n pi);
// the reference is its exact average over each field cell.
nlohmann::json runWalls(bool declareWalls, bool viscous = false) {
  const int cells = 8;
  const double L = 0.12, slab = L / cells, kappa = 1e-5, pi = 3.14159265358979323846;
  std::vector<std::array<double, 3>> lo, hi;
  for (int c = 0; c < cells; ++c) { lo.push_back({0, 0, c * slab * 1e3}); hi.push_back({30, 30, (c + 1) * slab * 1e3}); }
  trech::ml::FieldRegion region;
  region.shape = "box"; region.sizeMm = {30, 30, L * 1e3};
  if (declareWalls) region.walls = {{"z-", 1.0}, {"z+", 0.0}};
  trech::ml::FieldProperties props;
  props.diffusivityM2S = kappa;  // no viscosity: no flow method
  if (viscous) props.kinematicViscosityM2S = 1e-5;  // a flow lattice, but no body force drives it
  trech::ml::FieldEvolutionOptions opt;
  opt.cellMm = 5; opt.minElements = 16; opt.seed = 7;
  opt.referenceKind = "analytic";  // graded against the exact series solution
  FieldEvolution evolution(region, lo, hi, props, std::vector<double>(cells, 0.0), opt);
  auto exact = [&](double t) {
    std::vector<double> out(cells);
    for (int c = 0; c < cells; ++c) {
      const double a = c * slab, b = (c + 1) * slab;
      double v = 1.0 - 0.5 * (a + b) / L;  // cell mean of the linear part
      for (int n = 1; n <= 400; ++n) {
        const double k = n * pi / L;
        v += -2.0 / (n * pi) * (std::cos(k * a) - std::cos(k * b)) / (k * slab) * std::exp(-kappa * k * k * t);
      }
      out[static_cast<std::size_t>(c)] = v;
    }
    return out;
  };
  for (int frame = 0; frame <= 60; ++frame) {
    trech::ml::FieldEvolutionInput in;
    in.timeS = 4.0 * frame;
    in.reference = frame ? exact(in.timeS) : std::vector<double>(cells, 0.0);
    evolution.step(in);
  }
  return evolution.summary();
}

void dirichletWalls() {
  const auto walled = runWalls(true), open = runWalls(false);
  print("held walls", walled);
  check(!open.at("methods").at("lattice_dirichlet").value("available", true) &&
            open.at("methods").at("lattice_dirichlet").at("reason") == "no Dirichlet walls declared",
        "lattice_dirichlet was a candidate without declared walls");
  check(walled.at("methods").at("lattice_dirichlet").value("available", false), "lattice_dirichlet was not built for declared walls");
  const double dirichlet = rmse(walled, "lattice_dirichlet"), conductive = rmse(walled, "lattice_conductive");
  std::printf("held walls: lattice_dirichlet rmse %.5f, lattice_conductive %.5f, persistence %.5f, arbitrated %.5f\n",
              dirichlet, conductive, rmse(walled, "persistence"), walled.at("arbitrated_rmse").get<double>());
  check(dirichlet < 0.25 * conductive, "held walls: the Dirichlet lattice did not beat the zero-flux lattice by 4x");
  check(dirichlet < 0.25 * rmse(walled, "persistence"), "held walls: the Dirichlet lattice did not beat persistence by 4x");
  check(share(walled, "lattice_dirichlet") > 0.5, "held walls: the Dirichlet lattice did not emerge as the main choice");
  // The set operator counts a touched declared wall as a member of the cell's neighbour set.
  const auto& setWalls = walled.at("methods").at("neighbour_set_operator");
  std::printf("held walls: neighbour_set_operator rmse %.5f with %d wall members\n", rmse(walled, "neighbour_set_operator"),
              setWalls.at("wall_members").get<int>());
  check(setWalls.at("wall_members").get<int>() == 2 && rmse(walled, "neighbour_set_operator") < 0.25 * conductive,
        "held walls: the set operator did not take the declared walls into its neighbour sets");
  // The whole-run arbitrated figure carries the blind first informative call; after it the
  // choice follows the evidence and the arbitrated field tracks the Dirichlet lattice.
  for (std::size_t w = 1; w < 3; ++w) {
    const auto& p = walled.at("phases").at(w);
    check(p.at("arbitrated_rmse").get<double>() <= 1.5 * p.at("methods").at("lattice_dirichlet").at("rmse").get<double>(),
          "held walls: a later window's arbitration did not follow the Dirichlet lattice");
  }
  const auto& info = walled.at("methods").at("lattice_dirichlet").at("lattice").at("dirichlet_walls");
  check(info.at("z-") == 1.0 && info.at("z+") == 0.0, "held walls: the summary does not record the declared walls");
  bool refused = false;
  try {
    trech::ml::FieldRegion region;
    region.shape = "box"; region.sizeMm = {1, 1, 1}; region.walls = {{"side", 1.0}};
    FieldEvolution bad(region, {{0, 0, 0}}, {{1, 1, 1}}, trech::ml::FieldProperties{}, {0.0}, trech::ml::FieldEvolutionOptions{});
  } catch (const std::invalid_argument&) {
    refused = true;
  }
  check(refused, "a cylinder face on a box wall was accepted");
  check(walled.at("reference_kind") == "analytic" && walled.at("independent_anchor") == true &&
            !walled.contains("grading_note"),
        "held walls: the summary does not label its analytic reference as an independent anchor");
  bool unknownKind = false;
  try {
    trech::ml::FieldRegion region;
    region.shape = "box"; region.sizeMm = {1, 1, 1};
    trech::ml::FieldEvolutionOptions o;
    o.referenceKind = "oracle";
    FieldEvolution bad(region, {{0, 0, 0}}, {{1, 1, 1}}, trech::ml::FieldProperties{}, {0.0}, o);
  } catch (const std::invalid_argument&) {
    unknownKind = true;
  }
  check(unknownKind, "an unknown reference_kind was accepted");

  // The convective lattice holds the declared walls too, in its main lattice and its twin. With
  // no body force it reduces to conduction and follows the held-wall solution; without walls it
  // stays zero-flux and cannot. Held walls bound its scalar at tau- <= 1 (Lambda <= 1/4), so it
  // places the walls as lattice_dirichlet does; at its viscous timestep alone (tau- = 2.5,
  // Lambda = 1) the RMSE was 0.0073 against 0.0012.
  const auto flowWalled = runWalls(true, true), flowOpen = runWalls(false, true);
  const double convective = rmse(flowWalled, "lattice_convective"), unwalled = rmse(flowOpen, "lattice_convective");
  std::printf("held walls, flow lattice: lattice_convective rmse %.5f (walls) %.5f (none), lattice_dirichlet %.5f\n",
              convective, unwalled, rmse(flowWalled, "lattice_dirichlet"));
  check(convective < 0.25 * unwalled, "held walls: the convective lattice did not hold the declared walls");
  check(convective < 2.0 * rmse(flowWalled, "lattice_dirichlet"), "held walls: the convective lattice drifted from the Dirichlet lattice");
  const auto& lc = flowWalled.at("methods").at("lattice_convective");
  check(lc.at("lattice").at("dirichlet_walls").at("z-") == 1.0 && lc.at("twin").at("lattice").at("dirichlet_walls").at("z-") == 1.0,
        "held walls: the convective lattice or its twin does not record the declared walls");
  check(!flowOpen.at("methods").at("lattice_convective").at("lattice").contains("dirichlet_walls"),
        "open region: the convective lattice recorded walls nobody declared");
}

// 5. Across runs (its own CTest entry, trech_field_evolution_cross_run: five 61-frame runs).
void crossRun() {
  // 5. Across runs: learn on one exchange regime and export. Deployed frozen on the SAME
  // regime, the carried choice beats learning from scratch. Deployed frozen on a held-out
  // regime (another target and rate), it is the held-out test of the choice.
  {
    nlohmann::json trained, afterSame, atSame, afterHeld, atHeld, continued;
    const auto learning = runRegime(0.2, 10.0, nullptr, false, &trained);
    const auto same = runRegime(0.2, 10.0, &trained, true, &afterSame, &atSame);
    const auto fresh = runRegime(0.5, 4.0, nullptr, false, nullptr);
    const auto held = runRegime(0.5, 4.0, &trained, true, &afterHeld, &atHeld);
    const auto more = runRegime(0.5, 4.0, &trained, false, &continued);
    auto window = [](const nlohmann::json& s, int w) { return s.at("phases").at(w).at("arbitrated_rmse").get<double>(); };
    std::printf("across runs, first/last window arbitrated rmse: learning %.4f/%.4f; same regime frozen %.4f/%.4f; "
                "held-out regime untrained %.4f/%.4f, frozen %.4f/%.4f (oracle %.4f), continued %.4f/%.4f\n",
                window(learning, 0), window(learning, 2), window(same, 0), window(same, 2), window(fresh, 0),
                window(fresh, 2), window(held, 0), window(held, 2),
                held.at("phases").at(0).at("oracle_rmse").get<double>(), window(more, 0), window(more, 2));
    std::printf("unseen-context share: same regime frozen %.4f, held-out frozen %.4f, continued %.4f\n",
                same.value("unseen_context_share", 0.0), held.value("unseen_context_share", 0.0),
                more.value("unseen_context_share", 0.0));
    print("same regime, restored frozen", same);
    print("held-out regime, restored frozen", held);
    check(same.at("restored") == "frozen" && same.value("frozen", false),
          "a frozen restore was not reported in the summary");
    // Where its evidence is mature (the last window) the carried choice beats learning from
    // scratch, and over the run it is no worse. The opening window is decided by calls 1-2,
    // where neighbour_set_operator has no law yet in the learning run: a frozen arbiter
    // carries no evidence for it there, while a run learning from scratch fits it by call 3
    // (2026-12-04: frozen 0.162 vs scratch 0.160 in that window; 0.159 vs 0.194 before the
    // operator existed).
    check(window(same, 2) < window(learning, 2) &&
              same.at("arbitrated_rmse").get<double>() < 1.05 * learning.at("arbitrated_rmse").get<double>(),
          "a restored frozen arbiter did not beat learning from scratch on its own regime");
    // Held out: where the restored error laws are all remote (the opening step of a stronger
    // exchange), the median prior is used, so the frozen arbiter does no worse than learning
    // from scratch and beats every lattice. Until 2026-12-04 this was "within 1.15x the
    // oracle" (0.142 vs 0.130); neighbour_set_operator then lowered the oracle to 0.069 by
    // predicting the opening calls well, which a frozen arbiter has no evidence for (see the
    // same-regime check), while the frozen window itself improved (0.142 -> 0.141).
    auto best = [](const nlohmann::json& s, int w, const char* m) {
      return s.at("phases").at(w).at("methods").at(m).at("rmse").get<double>();
    };
    check(window(held, 0) <= window(fresh, 0) &&
              window(held, 0) < std::min(best(held, 0, "lattice_conductive"), best(held, 0, "lattice_convective")) &&
              held.value("unseen_context_share", 0.0) > 0.0,
          "a restored frozen arbiter did not fall back to the prior in contexts its evidence never covered");
    check(held.at("arbitrated_rmse").get<double>() < 0.5 * held.at("methods").at("persistence").at("rmse").get<double>(),
          "a restored frozen arbiter did not beat persistence on a held-out regime");
    check(afterSame.at("arbiter") == atSame.at("arbiter") && afterSame.at("method_states") == atSame.at("method_states") &&
              afterHeld.at("arbiter") == atHeld.at("arbiter") && afterHeld.at("method_states") == atHeld.at("method_states"),
          "a frozen field arbiter or learned method changed while deployed");
    check(atSame.at("arbiter").at("policy_score") == trained.at("arbiter").at("policy_score") &&
              atSame.at("arbiter").at("ew_log") == trained.at("arbiter").at("ew_log"),
          "the restored state was not applied at build");
    check(more.at("restored") == "continued" && !more.contains("frozen") && continued.at("arbiter") != trained.at("arbiter"),
          "a continued restore did not keep learning");

    // A state that does not fit the declared system fails the first step and builds nothing.
    nlohmann::json wrong = trained;
    wrong["cells"] = 9;
    bool threw = false;
    try { runRegime(0.5, 4.0, &wrong, true, nullptr); } catch (const std::invalid_argument&) { threw = true; }
    check(threw, "a field state for another system was accepted");
    bool badFormat = false;
    try { runRegime(0.5, 4.0, &trained.at("arbiter"), true, nullptr); } catch (const std::invalid_argument&) { badFormat = true; }
    check(badFormat, "a field state of another format was accepted");
  }
}

// 7. Level-dependent conduction kappa(T) = kappa0 (1 + beta T) in a closed column, with the
// declared diffusivity at the cold value kappa0 (so the declared property is wrong where the
// field is warm). The reference is a fine explicit solution whose face flux uses kappa at the
// pair's mean value. `phase` shifts the initial profile (a held-out run); `warm`/`frozen`
// restore an exported state first; `exported` receives the final state; `conservation`
// receives the worst relative change of the volume-weighted total by the set operator.
struct NeighbourRun {
  nlohmann::json summary, state;
  double conservation = 0.0;
  std::size_t conservedCalls = 0;
};

NeighbourRun runNeighbourSet(double phase, const nlohmann::json* warm, bool frozen) {
  const int cells = 16;
  const double L = 0.12, slab = L / cells, kappa0 = 1e-6, beta = 1.0, pi = 3.14159265358979323846;
  std::vector<std::array<double, 3>> lo, hi;
  for (int c = 0; c < cells; ++c) { lo.push_back({0, 0, c * slab * 1e3}); hi.push_back({30, 30, (c + 1) * slab * 1e3}); }
  trech::ml::FieldRegion region;
  region.shape = "box"; region.sizeMm = {30, 30, L * 1e3};
  trech::ml::FieldProperties props;
  props.diffusivityM2S = kappa0;  // the cold value: the declared property misses kappa's rise
  trech::ml::FieldEvolutionOptions opt;
  opt.cellMm = 5; opt.minElements = 16; opt.seed = 7;
  opt.referenceKind = "analytic";
  std::vector<double> t(cells);
  for (int c = 0; c < cells; ++c) {
    const double z = (c + 0.5) / cells;
    t[static_cast<std::size_t>(c)] = 0.5 + 0.3 * std::sin(2 * pi * 3 * z + phase) + 0.15 * std::sin(2 * pi * z + 2 * phase);
  }
  FieldEvolution evolution(region, lo, hi, props, t, opt);
  if (warm) evolution.restore(*warm, frozen);
  auto advance = [&](double seconds) {
    const double dt = 0.05 * slab * slab / (kappa0 * (1 + beta));
    for (double done = 0; done < seconds - 1e-12;) {
      const double h = std::min(dt, seconds - done);
      std::vector<double> next = t;
      for (int c = 0; c + 1 < cells; ++c) {
        const auto i = static_cast<std::size_t>(c);
        const double k = kappa0 * (1 + beta * 0.5 * (t[i] + t[i + 1]));
        const double flux = k * h / (slab * slab) * (t[i + 1] - t[i]);
        next[i] += flux; next[i + 1] -= flux;
      }
      t = next; done += h;
    }
  };
  NeighbourRun out;
  std::vector<double> start = t;
  for (int frame = 0; frame <= 60; ++frame) {
    if (frame > 0) advance(2.0);
    trech::ml::FieldEvolutionInput in;
    in.timeS = 2.0 * frame;
    in.reference = t;
    const auto r = evolution.step(in);
    const auto& m = r.at("methods").at("neighbour_set_operator");
    bool full = true;
    double net = 0, moved = 0;
    for (int c = 0; c < cells; ++c) {
      const auto& v = m.at("field").at(static_cast<std::size_t>(c));
      if (!v.is_number()) { full = false; break; }
      const double d = v.get<double>() - start[static_cast<std::size_t>(c)];
      net += d; moved += std::abs(d);
    }
    if (full && moved > 0) {
      out.conservation = std::max(out.conservation, std::abs(net) / moved);
      ++out.conservedCalls;
    }
    start = t;
  }
  out.summary = evolution.summary();
  out.state = nlohmann::json::parse(evolution.exportState(true).dump());
  return out;
}

// Steep fronts over lengthening intervals (1 s growing by 1.25x per call, to a diffusion number
// kappa dt / dz^2 of about 37), where a one-step law fitted on the shorter intervals overshoots:
// every set-operator prediction must stay in the field's range.
void boundedFront(double& worstExcess, double& boundedShare) {
  const int cells = 16;
  const double L = 0.12, slab = L / cells, kappa = 1e-5;
  std::vector<std::array<double, 3>> lo, hi;
  for (int c = 0; c < cells; ++c) { lo.push_back({0, 0, c * slab * 1e3}); hi.push_back({30, 30, (c + 1) * slab * 1e3}); }
  trech::ml::FieldRegion region;
  region.shape = "box"; region.sizeMm = {30, 30, L * 1e3};
  trech::ml::FieldProperties props;
  props.diffusivityM2S = kappa;
  trech::ml::FieldEvolutionOptions opt;
  opt.cellMm = 5; opt.minElements = 16; opt.seed = 7;
  std::vector<double> t(cells, 0.0);
  for (int c = 0; c < cells; ++c) t[static_cast<std::size_t>(c)] = (c / 4) % 2 ? 1.0 : 0.0;  // square wave
  FieldEvolution evolution(region, lo, hi, props, t, opt);
  Column column{t, slab, kappa};
  worstExcess = 0;
  double time = 0, interval = 1.0;
  for (int frame = 0; frame <= 24; ++frame) {
    if (frame > 0) { column.advance(interval, 0.0, 0.0); time += interval; interval *= 1.25; }
    // Re-sharpen every call so steep fronts keep arriving as the intervals lengthen.
    for (auto& v : column.t) v = v > 0.5 ? 1.0 : 0.0;
    trech::ml::FieldEvolutionInput in;
    in.timeS = time;
    in.reference = column.t;
    const auto r = evolution.step(in);
    for (const auto& v : r.at("methods").at("neighbour_set_operator").at("field"))
      if (v.is_number()) worstExcess = std::max({worstExcess, v.get<double>() - 1.0, -v.get<double>()});
  }
  boundedShare = evolution.summary().at("methods").at("neighbour_set_operator").at("bounded_share").get<double>();
}

// The range bound itself, on the registered method driven directly: three 10 mm cells in a row
// and a restored law whose diffusivity (100 mm^2/s over a 1 s interval) is far too large for a
// one-step update. Unbounded, the hot middle cell of a spike would fall to -1.
void rangeBound(double& middle, double& side, double& share) {
  const trech::ml::FieldMethodEntry* entry = nullptr;
  for (const auto& e : trech::ml::fieldMethodRegistry()) if (e.name == "neighbour_set_operator") entry = &e;
  if (!entry) throw std::runtime_error("no neighbour_set_operator registered");
  trech::ml::FieldSystem sys;
  sys.region.shape = "box"; sys.region.sizeMm = {10, 10, 30};
  for (int c = 0; c < 3; ++c) { sys.cellMin.push_back({0, 0, 10.0 * c}); sys.cellMax.push_back({10, 10, 10.0 * (c + 1)}); }
  sys.initial = {0, 1, 0};
  sys.options.minElements = 16;
  sys.offset = 0; sys.span = 1;
  sys.links = {{{1, 10.0}}, {{0, 10.0}, {2, 10.0}}, {{1, 10.0}}};
  sys.volumeMm3 = {1000, 1000, 1000};
  sys.exposedFraction = {0.8, 0.6, 0.8};
  sys.contextNames = FieldEvolution::contextNames();
  auto method = entry->make();
  const trech::ml::FieldEvolutionInput first;
  if (!method->build(sys, first).empty()) throw std::runtime_error("neighbour_set_operator refused a three-cell row");
  const std::size_t P = 6;
  std::vector<double> gram(P * P, 0.0), moment(P, 0.0);
  for (std::size_t k = 0; k < P; ++k) gram[k * P + k] = 1.0;
  moment[0] = 100.0; moment[4] = 1.0; moment[5] = 1.0;  // difference weight ~100 mm^2/s, drives ~1
  nlohmann::json range = nlohmann::json::array(), negative = nlohmann::json::array();
  for (std::size_t k = 0; k < P; ++k) { range.push_back(1e9); negative.push_back(-1e9); }
  method->restoreState({{"format", "trech_neighbour_set_operator_v1"},
                        {"features", {"difference", "difference_x_level", "difference_x_level_sq",
                                      "difference_x_abs_difference", "exchange_drive", "load_drive"}},
                        {"gram", gram}, {"moment", moment}, {"target_sq", 1e4 + 3.0}, {"rows", 100},
                        {"lo", negative}, {"hi", range}},
                       true);
  trech::ml::FieldEvolutionInput in;
  in.timeS = 1.0;
  const std::vector<double> state = {0, 1, 0}, context(3 * sys.contextNames.size(), 0.0);
  method->advance(trech::ml::FieldCall{in, 0.0, state, context});
  const auto field = method->prediction();
  middle = field[1]; side = field[0];
  share = method->report().at("bounded_share").get<double>();
}

void neighbourSet() {
  {
    double middle = 0, side = 0, share = 0;
    rangeBound(middle, side, share);
    std::printf("neighbour set, over-diffusive law on a spike: middle %.6f side %.6f bounded share %.3f\n", middle, side, share);
    check(middle == 0.0 && side >= 0.0 && side <= 1.0 && share > 0.0,
          "neighbour set: an over-diffusive one-step law left the range of the field");
  }
  {
    double excess = 0, bounded = 0;
    boundedFront(excess, bounded);
    std::printf("neighbour set, steep fronts over lengthening intervals: bounded share %.3f, worst excess %.2e\n", bounded, excess);
    check(excess <= 1e-12, "neighbour set: a prediction left the range of the field on a steep front");
  }
  const auto learn = runNeighbourSet(0.0, nullptr, false);
  print("level-dependent conduction", learn.summary);
  const auto& m = learn.summary.at("methods").at("neighbour_set_operator");
  check(m.value("available", false) && m.at("fitted").get<bool>(), "neighbour_set_operator was not built and fitted");
  const auto& tr = m.at("inferred_transport");
  const double offset = tr.at("field_offset").get<double>();
  const double expected = 1e-6 * (1 + offset), inferred = tr.at("diffusivity_at_offset_m2_s").get<double>();
  const double slope = tr.at("diffusivity_slope_m2_s_per_unit").get<double>();
  std::printf("neighbour set: inferred kappa(offset %.3f) %.4g m2/s (true %.4g, declared %.4g), slope %.4g (true 1e-06); "
              "conservation %.2e over %zu calls; rmse %.5f vs lattice_conductive %.5f, learned_operator %.5f, persistence %.5f\n",
              offset, inferred, expected, tr.at("declared_diffusivity_m2_s").get<double>(), slope, learn.conservation,
              learn.conservedCalls, rmse(learn.summary, "neighbour_set_operator"), rmse(learn.summary, "lattice_conductive"),
              rmse(learn.summary, "learned_operator"), rmse(learn.summary, "persistence"));
  check(std::abs(inferred - expected) < 0.05 * expected, "neighbour set: the inferred diffusivity at the offset level is off by > 5%");
  check(std::abs(slope - 1e-6) < 0.2e-6, "neighbour set: the inferred level dependence of the diffusivity is off by > 20%");
  check(m.at("bounded_share").get<double>() == 0.0, "neighbour set: the range bound acted on gentle conduction");
  check(learn.conservedCalls > 40 && learn.conservation < 1e-9,
        "neighbour set: the pair exchange changed the total of a closed field");
  check(rmse(learn.summary, "neighbour_set_operator") < 0.5 * rmse(learn.summary, "lattice_conductive"),
        "neighbour set: the set operator did not beat the lattice on the declared (cold) diffusivity by 2x");
  const auto& last = learn.summary.at("phases").at(2);
  const double lastSet = last.at("methods").at("neighbour_set_operator").at("rmse").get<double>();
  check(lastSet < last.at("methods").at("learned_operator").at("rmse").get<double>(),
        "neighbour set: the set operator did not beat the context-local learned operator in the last window");
  check(last.at("arbitrated_rmse").get<double>() <= 1.25 * lastSet,
        "neighbour set: the last window's arbitration did not follow the set operator");

  // Held out: another initial profile, the operator restored frozen. It predicts with the
  // weights it carried and learns nothing; the restored law still beats the lattice.
  const auto held = runNeighbourSet(1.3, &learn.state, true);
  const auto& hm = held.summary.at("methods").at("neighbour_set_operator");
  std::printf("neighbour set, held-out profile frozen: rmse %.5f vs lattice_conductive %.5f; frozen=%d\n",
              rmse(held.summary, "neighbour_set_operator"), rmse(held.summary, "lattice_conductive"),
              hm.value("frozen", false) ? 1 : 0);
  check(hm.value("frozen", false) && hm.at("weights") == m.at("weights"), "neighbour set: a frozen restore changed its weights");
  check(held.state.at("method_states").at("neighbour_set_operator") == learn.state.at("method_states").at("neighbour_set_operator"),
        "neighbour set: a frozen operator learned while deployed");
  check(rmse(held.summary, "neighbour_set_operator") < 0.5 * rmse(held.summary, "lattice_conductive"),
        "neighbour set: the restored law did not beat the lattice on a held-out profile");

  // A system whose cells share no face has an empty neighbour set: excluded with its reason.
  trech::ml::FieldRegion region;
  region.shape = "box"; region.sizeMm = {10, 10, 10};
  trech::ml::FieldProperties props;
  props.diffusivityM2S = 1e-6;
  FieldEvolution lone(region, {{0, 0, 0}}, {{10, 10, 10}}, props, {0.0}, trech::ml::FieldEvolutionOptions{});
  trech::ml::FieldEvolutionInput in;
  in.reference = {0.0};
  lone.step(in);
  const auto loneSummary = lone.summary();
  const auto& excluded = loneSummary.at("methods").at("neighbour_set_operator");
  check(!excluded.value("available", true) && excluded.at("reason").get<std::string>().find("share a face") != std::string::npos,
        "neighbour set: a system without shared faces did not exclude the set operator");
}

// Cases run in separate CTest entries so the slow ones run in parallel:
//   (no argument) every case; "core" cases 1-4; "walls" case 6; "cross_run" case 5;
//   "neighbour_set" case 7.
int main(int argc, char** argv) {
  const std::string only = argc > 1 ? argv[1] : "";
  if (!only.empty() && only != "core" && only != "walls" && only != "cross_run" && only != "neighbour_set") {
    std::fprintf(stderr, "unknown case group '%s' (core, walls, cross_run, neighbour_set)\n", only.c_str());
    return 2;
  }
  try {
    if (only.empty() || only == "walls") dirichletWalls();
    if (only.empty() || only == "cross_run") crossRun();
    if (only.empty() || only == "neighbour_set") neighbourSet();
    if (!only.empty() && only != "core") return failures ? 1 : 0;
    arbiterDomains();

    // 2. Evidence decides among the built-in methods. Whole-run figures include the first
    //    informative call, which no method can be chosen for by evidence; the later windows
    //    are out-of-sample time for everything learned before them.
    const auto diffusing = run(false, 1e-5), frozen = run(true, 1e-5);
    print("conducting reference", diffusing);
    print("frozen reference", frozen);
    const auto& names = diffusing.at("registered_methods");
    for (const char* m : {"lattice_convective", "lattice_conductive", "learned_operator", "persistence"})
      check(std::find(names.begin(), names.end(), m) != names.end(), std::string("built-in method not registered: ") + m);
    check(share(diffusing, "persistence") < 0.25, "a conducting reference did not make an evolving method emerge");
    check(diffusing.at("arbitrated_rmse").get<double>() < rmse(diffusing, "persistence"),
          "arbitration did not beat persistence on a conducting reference");
    check(diffusing.at("learned_policy_share").get<double>() > 0.1, "the learned per-domain selection was never used");
    // The set operator learns the exchange weight: the reference's explicit exchange step is
    // stronger than the declared rate's exact relaxation, which every lattice applies as declared.
    check(rmse(diffusing, "neighbour_set_operator") < 0.5 * rmse(diffusing, "lattice_conductive"),
          "the set operator did not correct the declared exchange the reference does not follow");
    for (std::size_t w = 1; w < 3; ++w) {
      const auto& p = diffusing.at("phases").at(w);
      // A single method is a full alternative only where it predicts every cell (a learned
      // operator abstains where it is remote from its support).
      double best = 1e300;
      for (const auto& [name, m] : p.at("methods").items())
        if (m.at("coverage").get<double>() > 0.999) best = std::min(best, m.at("rmse").get<double>());
      check(p.at("arbitrated_rmse").get<double>() <= 1.05 * best + 1e-4,
            "a later window's arbitration did not match the best full-coverage method (window " + std::to_string(w) + ")");
      check(p.at("arbitrated_rmse").get<double>() <= 2.5 * p.at("oracle_rmse").get<double>() + 1e-4,
            "a later window's arbitration is far from the per-cell oracle (window " + std::to_string(w) + ")");
      check(p.at("arbitrated_rmse").get<double>() < 0.5 * p.at("methods").at("persistence").at("rmse").get<double>(),
            "a later window's arbitration did not beat persistence (window " + std::to_string(w) + ")");
    }
    // Away from the exchange every method predicts "no change", so ties there are arbitrary;
    // where they differ, the evidence must remove most of the lattice error.
    const double latticeBest = std::min(rmse(frozen, "lattice_conductive"), rmse(frozen, "lattice_convective"));
    check(frozen.at("arbitrated_rmse").get<double>() < 0.25 * latticeBest,
          "a frozen reference did not make a non-evolving method emerge where methods differ");

    // Trech.Methods.Relax: an exchange whose per-step fraction rate * dt exceeds 1 would pass
    //    its target, so the lattice methods refuse it with a reason instead of overshooting.
    {
      const auto fast = run(false, 1e-5, nullptr, 1e6);
      const auto& lattice = fast.at("methods").at("lattice_conductive");
      std::printf("fast exchange: lattice_conductive failed=%d (%s)\n", lattice.at("failed").get<bool>() ? 1 : 0,
                  lattice.at("reason").get<std::string>().c_str());
      check(lattice.at("failed").get<bool>() &&
                lattice.at("reason").get<std::string>().find("Trech.Methods.Relax") != std::string::npos,
            "a relaxation fraction above 1 was not refused");
      check(fast.at("graded_cells").get<double>() > 0, "arbitration stopped when a lattice method refused");
    }

    // 4. No viscosity declared: the convective lattice is excluded with its reason.
    const auto still = run(false, 0.0);
    print("no viscosity declared", still);
    const auto& convective = still.at("methods").at("lattice_convective");
    check(!convective.at("available").get<bool>() && !convective.at("reason").get<std::string>().empty(),
          "an inapplicable method was not excluded with a reason");
    check(still.at("graded_cells").get<double>() > 0, "arbitration stopped when one method was inapplicable");
    check(still.at("phases").at(2).at("arbitrated_rmse").get<double>() <
              0.5 * still.at("phases").at(2).at("methods").at("persistence").at("rmse").get<double>(),
          "arbitration without the convective lattice did not beat persistence");

    // 3. A method registered later joins with no other change (here one that sees the answer).
    trech::ml::registerFieldMethod({"test_foresight", "test", "test only: predicts the coming reference",
                                    [] { return std::make_unique<ForesightMethod>(); }});
    bool duplicateRejected = false;
    try {
      trech::ml::registerFieldMethod({"persistence", "baseline", "duplicate", [] { return std::make_unique<ForesightMethod>(); }});
    } catch (const std::invalid_argument&) { duplicateRejected = true; }
    check(duplicateRejected, "a duplicate method name was accepted");
    std::vector<double> next;
    const auto extended = run(false, 1e-5, &next);
    print("with a registered method", extended);
    check(share(extended, "test_foresight") > 0.8, "a newly registered better method did not emerge");
    check(extended.at("arbitrated_rmse").get<double>() < diffusing.at("arbitrated_rmse").get<double>(),
          "a newly registered better method did not lower the arbitrated error");
    for (std::size_t w = 1; w < 3; ++w)
      check(extended.at("phases").at(w).at("arbitrated_rmse").get<double>() < 1e-9,
            "a newly registered exact method was not used in a later window");
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
  return failures ? 1 : 0;
}
