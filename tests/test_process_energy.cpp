#include "TemporaryDirectory.hpp"

#include "trech/js/JsRuntime.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

// Coupled sensible/latent energy accounting for process bindings (`energy_balance`).
// Synthetic constant-rate maps test the contract, not a physical phase-change response:
// a proposal is committed only when the declared energy terms balance the declared source.
namespace {
void writeModel(const std::filesystem::path& path, double dTdt, double dfdt) {
  const nlohmann::json model = {
      {"model", "generic_surrogate_v1"}, {"input_features", {"forcing"}},
      {"output_features", {"d_temperature_k_dt", "d_melt_fraction_dt"}},
      {"layers", {{{"weights", {{0.0}, {0.0}}}, {"bias", {dTdt, dfdt}}, {"activation", "none"}}}}};
  std::ofstream(path) << model.dump();
}
}  // namespace

int main() {
  namespace fs = std::filesystem;
  const trech::test::TemporaryDirectory fixture;
  const auto& directory = fixture.path();
  try {
    // Balanced: C dT + L df = 50 J/K * (-2 K/s) + 1e4 J * 0.01 /s = 0 W per element.
    writeModel(directory / "balanced.json", -2.0, 0.01);
    // Unbalanced: the melt costs 200 W but only 100 W of sensible heat is released.
    writeModel(directory / "unbalanced.json", -2.0, 0.02);
    // Pair heat flow (2026-12-16): q = 2 W/K * (T_b - T_a), a synthetic conductance. It tests
    // energy transport between elements of unequal heat capacity, not a conduction law.
    std::ofstream(directory / "conduct.json") << nlohmann::json{
        {"model", "generic_surrogate_v1"}, {"input_features", {"a_temperature_k", "b_temperature_k"}},
        {"output_features", {"d_temperature_k_dt"}},
        {"layers", {{{"weights", {{-2.0, 2.0}}}, {"bias", {0.0}}, {"activation", "none"}}}}}.dump();
    const auto scriptPath = directory / "main.js";
    {
      std::ofstream script(scriptPath);
      for (const auto* file : {"trech_process_runtime.js", "trech_process_operators.js"})
        script << "TRECH_INCLUDE(" << nlohmann::json((fs::path(TRECH_SOURCE_DIR) / "js" / file).string()).dump() << ");\n";
      script << R"JS(
function check(ok, message) { if (!ok) throw new Error(message); }
function rejects(fn, pattern) {
  let caught = null; try { fn(); } catch (error) { caught = String(error.message || error); }
  check(caught !== null, 'Invalid contract accepted');
  if (pattern) check(pattern.test(caught), 'Unexpected error: ' + caught);
}
globalThis.TRECH_CONFIG = {models: [
  {name:'balanced', path:'balanced.json', scale:'meso', operator_role:'melt_ok', element_kind:'wax', required_context_keys:['forcing']},
  {name:'unbalanced', path:'unbalanced.json', scale:'meso', operator_role:'melt_bad', element_kind:'wax', required_context_keys:['forcing']},
  {name:'conduct', path:'conduct.json', scale:'meso', operator_role:'conduct', element_kind:'cell'}
]};
const base = {id:'melt', operation:'evolve', operator_role:'melt_ok', element_kind:'wax',
  fields:[{name:'temperature_k', unit:'K', min:0}, {name:'melt_fraction', unit:'1', min:0, max:1}],
  aux:[{name:'heat_capacity', unit:'J/K', min:0}, {name:'latent_heat', unit:'J', min:0}],
  context:[{name:'forcing', unit:'1'}, {name:'heating_w', unit:'W'}],
  provenance:{basis:'Synthetic boundary test only'}};
const energy = {unit:'J', terms:[{field:'temperature_k', per_unit:'heat_capacity'},
                                 {field:'melt_fraction', per_unit:'latent_heat'}]};
// Bind-time declaration checks.
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy, unit:'K'}}), /not an energy/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy,
  terms:[{field:'pressure', per_unit:'heat_capacity'}]}}), /not a state field/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy,
  terms:[{field:'temperature_k', per_unit:'mass_kg'}]}}), /declared aux/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, aux:[{name:'heat_capacity', unit:'kg'}, {name:'latent_heat', unit:'J'}],
  energy_balance:energy}), /not energy/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy, source:'forcing'}}), /not a power/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy, source:'missing'}}), /declared context/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy, scope:'pairs'}}), /scope/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy, relative_tolerance:-1}}), />= 0/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy,
  terms:[energy.terms[0], energy.terms[0]]}}), /Duplicate/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({id:'swap', operation:'react', operator_role:'r', element_kind:'wax',
  species:[{name:'a', unit:'parcel'}], channels:[{name:'c', delta:{a:0}}], conservation:[{name:'n', coefficients:{a:1}}],
  provenance:{basis:'Synthetic boundary test only'}, energy_balance:energy}), /channels, not terms/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({id:'pairs', operation:'interact', operator_role:'melt_ok', element_kind:'wax',
  fields:[{name:'temperature_k', unit:'K', symmetry:'antisymmetric'}], aux:[{name:'heat_capacity', unit:'J/K'}],
  spatial:{axes:{x:'x', y:'y', z:'z'}, unit:'m', cutoff:1}, provenance:{basis:'Synthetic boundary test only'},
  energy_balance:{unit:'J', scope:'element', terms:[{field:'temperature_k', per_unit:'heat_capacity'}]}}), /scope total/);
check(TRECH_PROCESS_OPERATORS.bind(base).energy === undefined, 'energy audit without the declaration');
// Reaction enthalpy on react bindings (2026-12-08). A fake engine fires a planned channel per
// element, as ctx.react does (at most one channel per element, complete integer delta).
const reaction = {id:'cell', operation:'react', operator_role:'cell_reaction', element_kind:'cell',
  species:[{name:'water', unit:'molecule'}, {name:'hydrogen', unit:'molecule'}, {name:'oxygen', unit:'molecule'}],
  aux:[{name:'h_split', unit:'J'}, {name:'h_burn', unit:'J'}, {name:'cell_power_w', unit:'W'}],
  context:[{name:'power_w', unit:'W'}],
  channels:[{name:'split', delta:{water:-2, hydrogen:2, oxygen:1}}, {name:'burn', delta:{water:2, hydrogen:-2, oxygen:-1}}],
  conservation:[{name:'H', coefficients:{water:2, hydrogen:2}}, {name:'O', coefficients:{water:1, oxygen:2}}],
  provenance:{basis:'Synthetic boundary test only'}};
const enthalpy = {unit:'J', channels:[{channel:'split', enthalpy:'h_split'}, {channel:'burn', enthalpy:'h_burn'}]};
rejects(() => TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:{unit:'J', channels:[enthalpy.channels[0]]}}),
  /every channel: burn/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:{...enthalpy,
  channels:[...enthalpy.channels, {channel:'leak', enthalpy:'h_burn'}]}}), /not a declared channel/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:{...enthalpy,
  channels:[enthalpy.channels[0], enthalpy.channels[0]]}}), /Duplicate/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:{...enthalpy,
  channels:[enthalpy.channels[0], {channel:'burn', enthalpy:'missing'}]}}), /declared aux/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...reaction, aux:[{name:'h_split', unit:'J'}, {name:'h_burn', unit:'K'}],
  energy_balance:enthalpy}), /energy per firing/);
// Two channels with one delta but different enthalpies bind since 2026-12-09: the engine names
// the fired channel. Only an engine that names none (delta fallback) is refused at the step.
const twins = TRECH_PROCESS_OPERATORS.bind({...reaction, channels:[...reaction.channels,
  {name:'burn_again', delta:{water:2, hydrogen:-2, oxygen:-1}}], energy_balance:{...enthalpy,
  channels:[...enthalpy.channels, {channel:'burn_again', enthalpy:'h_split'}]}});
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:{...energy, channels:enthalpy.channels}}),
  /react bindings/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({id:'pairs', operation:'interact', operator_role:'melt_ok', element_kind:'wax',
  fields:[{name:'temperature_k', unit:'K', symmetry:'antisymmetric'}], aux:[{name:'heat_capacity', unit:'J/K'},
  {name:'pair_power', unit:'W'}], spatial:{axes:{x:'x', y:'y', z:'z'}, unit:'m', cutoff:1},
  provenance:{basis:'Synthetic boundary test only'}, energy_balance:{unit:'J', source:'pair_power',
  terms:[{field:'temperature_k', per_unit:'heat_capacity'}]}}), /context source/);
const plan = (fired) => ({runtime:{mode:'predictive'}, react(spec) {
  fired.forEach((name, i) => {
    const channel = spec.channels.find(c => c.name === name);
    if (channel) for (const [species, d] of Object.entries(channel.delta)) spec.state[species][i] += d;
  });
  return {ran:true, inferenceCount:fired.length};
}});
const cells = () => ({water:[10, 10, 10], hydrogen:[4, 4, 4], oxygen:[2, 2, 2],
  h_split:[500, 500, 500], h_burn:[-480, -480, -480], cell_power_w:[0, 0, 0]});
// As ctx.react with report_channels: the same firing, and the channel named per element.
const named = (fired, names = fired) => ({runtime:{mode:'predictive'}, react(spec) {
  check(spec.report_channels === true, 'a reaction-energy binding asks the engine to name channels');
  const result = plan(fired).react(spec);
  return {...result, elementChannels:names};
}});
let twin = twins.advance(named(['burn_again', 'burn', null]), cells(), 1, {power_w:0});
check(twin.accepted && twin.energy.attribution === 'engine' && twin.energy.absorbed.join() === '500,-480,0' &&
  twin.energy.per_channel.burn_again.fired === 1 && twin.energy.per_channel.burn.fired === 1,
  'same-delta channels book the engine-named enthalpy: ' + JSON.stringify(twin.energy));
twin = twins.advance(plan(['burn_again', 'burn', null]), cells(), 1, {power_w:0});
check(!twin.accepted && twin.error.code === 'invalid_proposal' && /named no fired channel.*share element 0/.test(twin.error.message),
  'the delta fallback refuses same-delta channels with different enthalpies: ' + JSON.stringify(twin.error));
twin = twins.advance(plan([null, 'split', null]), cells(), 1, {power_w:0});
check(twin.accepted && twin.energy.attribution === 'delta' && twin.energy.absorbed.join() === '0,500,0',
  'the delta fallback still books an unambiguous channel');
twin = twins.advance(named(['split', 'burn', null], ['burn', 'burn', null]), cells(), 1, {power_w:0});
check(!twin.accepted && /not by its named channel burn/.test(twin.error.message), 'a named channel must match the change');
twin = twins.advance(named(['split', null, null], [null, null, null]), cells(), 1, {power_w:0});
check(!twin.accepted && /names no fired channel/.test(twin.error.message), 'a change needs a named channel');
twin = twins.advance(named([null, null, null], ['leak', null, null]), cells(), 1, {power_w:0});
check(!twin.accepted && /undeclared channel/.test(twin.error.message), 'an undeclared named channel is refused');
twin = twins.advance(named([null, null, null], [null]), cells(), 1, {power_w:0});
check(!twin.accepted && /one channel or null per element/.test(twin.error.message), 'elementChannels has one entry per element');
const fired = plan(['split', 'burn', null]);
const reported = TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:enthalpy});
let state = cells();
let step = reported.advance(fired, state, 1, {power_w:0});
check(step.accepted && step.energy.absorbed.join() === '500,-480,0' && step.energy.net_absorbed === 20 &&
  step.energy.uptake === 500 && step.energy.released === 480 && step.energy.supplied === null &&
  step.energy.per_channel.split.fired === 1 && step.energy.per_channel.burn.energy === -480,
  'reaction enthalpy reported per element and channel: ' + JSON.stringify(step.energy));
check(state.water.join() === '8,12,10', 'reported step committed');
const paid = TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:{...enthalpy, source:'power_w'}});
state = cells();
step = paid.advance(fired, state, 1, {power_w:300});
check(!step.accepted && step.ran && step.error.code === 'energy_imbalance' && /element 0 by 200/.test(step.error.message),
  'an endothermic firing beyond the source is refused: ' + JSON.stringify(step.error));
check(state.water.join() === '10,10,10', 'a refused reaction leaves the inventories untouched');
step = paid.advance(fired, cells(), 2, {power_w:300});
check(step.accepted && step.energy.max_excess === 0, '600 J over two seconds pays the 500 J split');
const pooled = TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:{...enthalpy, source:'power_w', scope:'total'}});
step = pooled.advance(fired, cells(), 1, {power_w:10});
check(!step.accepted && /by 10 J/.test(step.error.message), 'total scope: the burn pays most of the split');
check(pooled.advance(fired, cells(), 1, {power_w:25}).accepted, 'total scope with enough power');
const perCell = TRECH_PROCESS_OPERATORS.bind({...reaction, energy_balance:{...enthalpy, source:'cell_power_w'}});
const wired = cells(); wired.cell_power_w = [500, 0, 0];
check(perCell.advance(fired, wired, 1, {power_w:0}).accepted, 'an aux power source pays each cell');
const kilo = TRECH_PROCESS_OPERATORS.bind({...reaction, aux:[{name:'h_split', unit:'kJ'}, {name:'h_burn', unit:'kJ'},
  {name:'cell_power_w', unit:'W'}], energy_balance:enthalpy});
const kiloState = cells(); kiloState.h_split = [0.5, 0.5, 0.5]; kiloState.h_burn = [-0.48, -0.48, -0.48];
check(Math.abs(kilo.advance(fired, kiloState, 1, {power_w:0}).energy.net_absorbed - 20) < 1e-9, 'kJ enthalpy factor');
const rogue = {runtime:{mode:'predictive'}, react(spec) { spec.state.water[0] -= 2; spec.state.hydrogen[0] += 2;
  spec.state.oxygen[0] += 1; spec.state.water[1] -= 4; spec.state.hydrogen[1] += 4; spec.state.oxygen[1] += 2;
  return {ran:true}; }};
step = reported.advance(rogue, cells(), 1, {power_w:0});
check(step.error && step.error.code === 'invalid_proposal' && /no declared channel/.test(step.error.message),
  'a delta that is no single channel is refused');
// Coupling: the reaction's released heat feeds a thermal binding through a per-element aux power.
const heated = TRECH_PROCESS_OPERATORS.bind({...base, aux:[...base.aux, {name:'reaction_power_w', unit:'W'}],
  energy_balance:{...energy, source:'reaction_power_w'}});
const warm = (rise) => ({runtime:{mode:'predictive'}, evolve(spec) {
  spec.state.temperature_k = spec.state.temperature_k.map((t, i) => t + rise[i]); return {ran:true}; }});
const released = reported.advance(fired, cells(), 1, {power_w:0}).energy.absorbed.map(e => -e);
const parcel = () => ({temperature_k:[300, 300, 300], melt_fraction:[0, 0, 0], heat_capacity:[50, 50, 50],
  latent_heat:[1e4, 1e4, 1e4], reaction_power_w:released.map(e => e / 1)});
step = heated.advance(warm([-10, 9.6, 0]), parcel(), 1, {forcing:0, heating_w:0});
check(step.accepted && step.energy.max_residual < 1e-9, 'reaction heat balances the thermal step: ' + JSON.stringify(step));
step = heated.advance(warm([0, 0, 0]), parcel(), 1, {forcing:0, heating_w:0});
check(step.error && step.error.code === 'energy_imbalance', 'a thermal step that drops the reaction heat is refused');
const heatedTotal = TRECH_PROCESS_OPERATORS.bind({...base, aux:[...base.aux, {name:'reaction_power_w', unit:'W'}],
  energy_balance:{...energy, source:'reaction_power_w', scope:'total'}});
check(heatedTotal.advance(warm([0, -0.4, 0]), parcel(), 1, {forcing:0, heating_w:0}).accepted,
  'total scope sums the per-element aux power (net 20 J absorbed cools the pool by 20 J)');
const bound = TRECH_PROCESS_OPERATORS.bind({...base, energy_balance:energy});
check(bound.energy.scope === 'element' && bound.energy.terms.length === 2 && bound.energy.terms[1].factor === 1,
  'bound energy audit');
// kJ latent heat is converted by the unit factor, not reinterpreted.
const scaled = TRECH_PROCESS_OPERATORS.bind({...base, aux:[{name:'heat_capacity', unit:'J/K'}, {name:'latent_heat', unit:'kJ'}],
  energy_balance:energy});
check(Math.abs(scaled.energy.terms[1].factor - 1000) < 1e-9, 'kJ factor');
const unbalanced = TRECH_PROCESS_OPERATORS.bind({...base, operator_role:'melt_bad', energy_balance:energy});
const powered = TRECH_PROCESS_OPERATORS.bind({...base, operator_role:'melt_bad', energy_balance:{...energy, source:'heating_w'}});
const total = TRECH_PROCESS_OPERATORS.bind({...base, operator_role:'melt_bad', energy_balance:{...energy, scope:'total',
  source:'heating_w'}});
const unchecked = TRECH_PROCESS_OPERATORS.bind({...base, operator_role:'melt_bad'});
// Energy transport between elements (2026-12-16): a pair binding whose temperature field names
// its heat capacity as the exchanged quantity's capacity. The engine accumulates the pair's
// heat flow (W) and divides each member's net receipt by its own heat capacity.
const pair = {id:'conduct', operation:'interact', operator_role:'conduct', element_kind:'cell',
  fields:[{name:'temperature_k', unit:'K', min:0, symmetry:'antisymmetric', capacity:'heat_capacity'}],
  aux:[{name:'heat_capacity', unit:'J/K', min:0}],
  spatial:{axes:{x:'x', y:'y', z:'z'}, unit:'m', cutoff:1.5},
  provenance:{basis:'Synthetic boundary test only'},
  energy_balance:{unit:'J', terms:[{field:'temperature_k', per_unit:'heat_capacity'}]}};
const plainPair = {...pair, id:'conduct_plain', fields:[{name:'temperature_k', unit:'K', min:0, symmetry:'antisymmetric'}]};
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, fields:[{...base.fields[0], capacity:'heat_capacity'}, base.fields[1]]}),
  /interact/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...pair, fields:[{...pair.fields[0], symmetry:'symmetric'}]}), /antisymmetric/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...pair, fields:[{...pair.fields[0], capacity:'mass'}]}), /declared aux/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...pair, aux:[{name:'heat_capacity', unit:'J/K', min:-1}]}), /negative/);
// The dimensional audit reads a capacity-weighted rate as the exchanged quantity's flow.
const audited = (out) => TRECH_PROCESS_OPERATORS.bind({...pair, dimensional_check:true,
  model_units:{inputs:{a_temperature_k:'K', b_temperature_k:'K'}, outputs:{d_temperature_k_dt:out}}});
check(audited('W').dimensions.checks[0].ok && audited('J/s').dimensions.checks[0].ok, 'a heat flow in W is the rate');
rejects(() => audited('K/s'), /unit\(heat_capacity\) x unit\(temperature_k\)\/s/);
const carried = TRECH_PROCESS_OPERATORS.bind(pair), uncarried = TRECH_PROCESS_OPERATORS.bind(plainPair);
check(carried.energy.scope === 'total' && carried.energy.terms[0].carried === true &&
  uncarried.energy.terms[0].carried === false, 'the bound energy audit names the carried term');
const cells3 = (capacity = [10, 1000, 50]) => ({temperature_k:[400, 300, 350], heat_capacity:capacity,
  x:[0, 1, 2], y:[0, 0, 0], z:[0, 0, 0]});
let reached = false;
const host = {runtime:{mode:'predictive'}, interact(spec) {
  reached = true;
  check(spec.fields[0].capacity === 'heat_capacity', 'the capacity reaches the engine');
  return {ran:false};
}};
check(carried.advance(host, cells3([10, 0, 50]), 0.25).error.code === 'invalid_binding' && !reached,
  'a zero heat capacity never reaches the engine');
carried.advance(host, cells3(), 0.25);
check(reached, 'a positive capacity is passed on');
// Bounds (2026-12-16): over a long step the light hot cell would lose more heat than it holds above
// 0 K. Clamping it at 0 K creates energy and the carried balance refuses the step; `bounds: "limit"`
// scales the exchange so the cell stops at 0 K and the energy is kept.
const limitedPair = {...pair, id:'conduct_limited', fields:[{...pair.fields[0], bounds:'limit'}]};
rejects(() => TRECH_PROCESS_OPERATORS.bind({...pair, fields:[{...pair.fields[0], bounds:'squeeze'}]}), /clamp.*limit/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...base, fields:[{...base.fields[0], bounds:'limit'}, base.fields[1]]}),
  /interact/);
rejects(() => TRECH_PROCESS_OPERATORS.bind({...limitedPair,
  fields:[{...limitedPair.fields[0], symmetry:'symmetric', capacity:undefined}]}), /antisymmetric/);
const clampedPair = TRECH_PROCESS_OPERATORS.bind(pair), limiting = TRECH_PROCESS_OPERATORS.bind(limitedPair);
const cells2 = () => ({temperature_k:[400, 300], heat_capacity:[10, 1000], x:[0, 1], y:[0, 0], z:[0, 0]});
globalThis.TRECH_HOOKS = {onEventEnd(ctx) {
  const clampedCells = cells2(), limitedCells = cells2();
  ctx.emit('bounds', {clamped: clampedPair.advance(ctx, clampedCells, 30), clampedState: clampedCells,
    limited: limiting.advance(ctx, limitedCells, 30), limitedState: limitedCells});
  const moved = cells3(), plainMoved = cells3();
  let engineRefusal = null;
  try {
    ctx.interact({dt:1, fields:[{name:'temperature_k', capacity:'heat_capacity'}],
      state:{temperature_k:[1, 2]}, aux:{heat_capacity:[1, -1]}, positions:{x:[0, 1], y:[0, 0], z:[0, 0]}, cutoff:2,
      operator_role:'conduct', element_kind:'cell'});
  } catch (error) { engineRefusal = String(error.message || error); }
  ctx.emit('transport', {
    carried: carried.advance(ctx, moved, 0.25), carriedState: moved,
    plain: uncarried.advance(ctx, plainMoved, 0.25), plainState: plainMoved, engineRefusal});
  const parcels = (latent) => ({temperature_k:[320, 330], melt_fraction:[0.2, 0.5],
    heat_capacity:[50, 50], latent_heat:[latent, latent]});
  const ok = parcels(1e4), kj = parcels(10), bad = parcels(1e4), fed = parcels(1e4), sum = parcels(1e4), raw = parcels(1e4);
  ctx.emit('energy', {
    ok: bound.advance(ctx, ok, 1, {forcing:0, heating_w:0}), okState: ok,
    kj: scaled.advance(ctx, kj, 1, {forcing:0, heating_w:0}), kjState: kj,
    bad: unbalanced.advance(ctx, bad, 1, {forcing:0, heating_w:0}), badState: bad,
    fed: powered.advance(ctx, fed, 1, {forcing:0, heating_w:100}), fedState: fed,
    // 100 W per element is 200 W for the two parcels: a total-scope source of 100 W leaves 100 W.
    sum: total.advance(ctx, sum, 1, {forcing:0, heating_w:100}), sumState: sum,
    sumOk: total.advance(ctx, parcels(1e4), 1, {forcing:0, heating_w:200}),
    raw: unchecked.advance(ctx, raw, 1, {forcing:0, heating_w:0}), rawState: raw});
}};
)JS";
    }
    trech::JsRuntime runtime;
    (void)runtime.evalExperimentAndGetConfigJson(scriptPath.string());
    trech::HookRuntimeContext context;
    context.seed = 3;
    context.determinismMode = "predictive";
    runtime.dispatchHook("onEventEnd", context, nullptr, false);
    const auto emits = runtime.takeEmittedRecords();
    if (emits.size() != 3) throw std::runtime_error("Missing bounds, transport or energy emit");
    const auto bounds = nlohmann::json::parse(emits[0].payloadJson);
    const auto transport = nlohmann::json::parse(emits[1].payloadJson);
    const auto out = nlohmann::json::parse(emits[2].payloadJson);
    auto require = [](bool ok, const char* what) { if (!ok) throw std::runtime_error(what); };
    // q = 2 W/K * 100 K = 200 W for 30 s is 6000 J, but the 10 J/K cell holds 4000 J above 0 K.
    const auto& clampedStep = bounds.at("clamped");
    require(clampedStep.at("ran") == true && clampedStep.at("accepted") == false &&
                clampedStep.at("error").at("code") == "energy_imbalance" &&
                bounds.at("clampedState").at("temperature_k")[0] == 400 && !clampedStep.contains("limited"),
            "a clamped exchange that hits 0 K creates energy and is refused");
    const auto& limitedStep = bounds.at("limited");
    const auto& limitedT = bounds.at("limitedState").at("temperature_k");
    require(limitedStep.at("accepted") == true && std::abs(limitedT[0].get<double>()) < 1e-9 &&
                std::abs(limitedT[1].get<double>() - 304.0) < 1e-9 &&
                limitedStep.at("energy").at("max_residual").get<double>() < 1e-9 &&
                std::abs(limitedStep.at("energy").at("transported").get<double>() - 4000.0) < 1e-6,
            "a limited exchange stops the light cell at 0 K and moves the 4000 J it holds");
    require(limitedStep.at("limited").at("exchanges") == 1 &&
                std::abs(limitedStep.at("limited").at("min_factor").get<double>() - 2.0 / 3.0) < 1e-12,
            "the step reports one exchange limited to 2/3");
    // Heat moves from the light hot cell (10 J/K) and the medium cell (50 J/K) into the heavy
    // cold one (1000 J/K): -50 J, +75 J, -25 J over 0.25 s, so -5 K, +0.075 K, -0.5 K.
    const auto& carriedStep = transport.at("carried");
    const auto& moved = transport.at("carriedState").at("temperature_k");
    require(carriedStep.at("accepted") == true && carriedStep.at("ran") == true &&
                std::abs(moved[0].get<double>() - 395.0) < 1e-9 &&
                std::abs(moved[1].get<double>() - 300.075) < 1e-9 &&
                std::abs(moved[2].get<double>() - 349.5) < 1e-9,
            "the capacity-weighted exchange moves heat by each cell's own heat capacity");
    require(carriedStep.at("energy").at("scope") == "total" &&
                carriedStep.at("energy").at("max_residual").get<double>() < 1e-9 &&
                std::abs(carriedStep.at("energy").at("transported").get<double>() - 75.0) < 1e-9,
            "the carried exchange keeps total energy and reports the 75 J moved between cells");
    const auto& plainStep = transport.at("plain");
    require(plainStep.at("accepted") == false && plainStep.at("ran") == true &&
                plainStep.at("error").at("code") == "energy_imbalance" &&
                transport.at("plainState").at("temperature_k")[0] == 400,
            "an exchange of temperature between unequal heat capacities creates energy and is refused");
    require(transport.at("engineRefusal").is_string() &&
                transport.at("engineRefusal").get<std::string>().find("finite and positive") != std::string::npos,
            "ctx.interact refuses a non-positive capacity");
    const auto& ok = out.at("ok");
    require(ok.at("accepted") == true && ok.at("energy").at("scope") == "element" &&
                ok.at("energy").at("max_residual").get<double>() < 1e-9 &&
                std::abs(ok.at("energy").at("gross_exchange").get<double>() - 400.0) < 1e-9,
            "a balanced sensible/latent proposal is committed with its residual");
    require(out.at("okState").at("temperature_k")[0] == 318 &&
                std::abs(out.at("okState").at("melt_fraction")[0].get<double>() - 0.21) < 1e-12,
            "the balanced proposal changed the state");
    require(out.at("kj").at("accepted") == true, "a kJ latent heat balances through its unit factor");
    const auto& bad = out.at("bad");
    require(bad.at("accepted") == false && bad.at("ran") == true &&
                bad.at("error").at("code") == "energy_imbalance",
            "an unbalanced proposal is refused as energy_imbalance");
    require(out.at("badState").at("temperature_k")[0] == 320 && out.at("badState").at("melt_fraction")[1] == 0.5,
            "a refused proposal leaves the state untouched");
    require(out.at("fed").at("accepted") == true && out.at("fedState").at("temperature_k")[0] == 318,
            "a declared 100 W source pays for the extra melt");
    require(out.at("sum").at("error").at("code") == "energy_imbalance" && out.at("sumOk").at("accepted") == true,
            "total scope balances the population against the total source");
    require(out.at("raw").at("accepted") == true && !out.at("raw").contains("energy"),
            "a contract without energy_balance is unchanged");
    context.determinismMode = "strict";
    runtime.dispatchHook("onEventEnd", context, nullptr, false);
    const auto strictEmits = runtime.takeEmittedRecords();
    const auto strict = nlohmann::json::parse(strictEmits.at(2).payloadJson);
    require(nlohmann::json::parse(strictEmits.at(1).payloadJson).at("carried").at("error").at("code") == "strict_disabled",
            "strict mode does not transport energy");
    require(nlohmann::json::parse(strictEmits.at(0).payloadJson).at("limited").at("error").at("code") == "strict_disabled",
            "strict mode does not limit an exchange either");
    require(strict.at("ok").at("error").at("code") == "strict_disabled", "strict mode does not advance");
    std::cout << "Process energy balance: declarations, sensible/latent balance, sources, scopes, refusal, "
                 "reaction enthalpy, reaction-heat coupling, energy transport between elements and limited bounds pass\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
