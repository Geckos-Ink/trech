// Data-only contracts for process libraries. No model selection or physical law
// lives here: engine operators still own inference, RNG and execution reports.
(function() {
  // Engine trace channel (docs/engine/engine_trace.md), silent unless tracing is on. trech and the
  // Node model loader provide TRECH_TRACE, plain Node loads js/trech_trace.js, any other host
  // gets a no-op. Logging never changes a result.
  const trace = (globalThis.TRECH_TRACE || (typeof require === "function" ? require("./trech_trace.js") : null) ||
    {channel: () => ({info() {}, log() {}, debug() {}, trace() {}, count() {}, enabled: () => false,
      span: (name, fn) => fn()})}).channel("process_operators");
  if (globalThis.TRECH_PROCESS_OPERATORS) return;
  const copy = value => JSON.parse(JSON.stringify(value));
  const own = (object, key) => Object.prototype.hasOwnProperty.call(object, key);
  function requireText(value, label) {
    if (typeof value !== "string" || !value.trim()) throw new Error(label + " must be explicit");
  }
  function declarations(items, label, required) {
    if (!Array.isArray(items) || (required && !items.length)) throw new Error("Invalid " + label);
    const names = new Set();
    for (const item of items) {
      requireText(item.name, label + " name");
      requireText(item.unit, label + " unit");
      if (["__proto__", "constructor", "prototype"].includes(item.name) || names.has(item.name))
        throw new Error("Duplicate or reserved " + label + ": " + item.name);
      names.add(item.name);
      for (const bound of ["min", "max"])
        if (item[bound] !== undefined && !Number.isFinite(item[bound])) throw new Error("Invalid " + label + " bound");
      if (item.min !== undefined && item.max !== undefined && item.min > item.max)
        throw new Error("Reversed " + label + " bounds");
    }
  }
  function exactSum(sum, coefficient, value) {
    const product = coefficient * value;
    if (!Number.isSafeInteger(product) || !Number.isSafeInteger(sum + product))
      throw new Error("Conservation exceeds exact integer range");
    return sum + product;
  }
  function unitMaps(units) {
    if (!units || typeof units !== "object" || Array.isArray(units) || Object.keys(units).length !== 2)
      throw new Error("Model units require input/output maps");
    for (const side of ["inputs", "outputs"]) {
      const map = units[side];
      if (!map || typeof map !== "object" || Array.isArray(map) || !Object.keys(map).length)
        throw new Error("Model units require nonempty " + side);
      for (const [name, unit] of Object.entries(map)) {
        requireText(name, "Model feature name");
        requireText(unit, "Model feature unit");
        if (["__proto__", "constructor", "prototype"].includes(name) || unit.includes("\0"))
          throw new Error("Invalid model feature unit declaration");
      }
    }
  }
  // ---- unit labels: dimensional analysis and multiplicative conversion ----
  // A label is a product of factors joined by "*", "." or " " and divided by "/"
  // (left to right: "mol/L/s" = mol L^-1 s^-1), each factor a symbol with an
  // optional integer power ("m^2", "s^-1", "m2"). "1" is dimensionless. Affine
  // temperature scales (degC/degF) are rejected: they need an offset, not a
  // factor. Parsing reads labels; it never certifies a model's physical units.
  const DIMENSIONS = ["m", "kg", "s", "A", "K", "mol", "cd"];
  const unitDef = (scale, m = 0, kg = 0, s = 0, A = 0, K = 0, mol = 0, cd = 0) =>
    ({scale, dims: [m, kg, s, A, K, mol, cd]});
  const UNIT_SYMBOLS = {
    "1": unitDef(1), "%": unitDef(0.01), rad: unitDef(1), sr: unitDef(1),
    m: unitDef(1, 1), g: unitDef(1e-3, 0, 1), s: unitDef(1, 0, 0, 1), A: unitDef(1, 0, 0, 0, 1),
    K: unitDef(1, 0, 0, 0, 0, 1), mol: unitDef(1, 0, 0, 0, 0, 0, 1), cd: unitDef(1, 0, 0, 0, 0, 0, 0, 1),
    min: unitDef(60, 0, 0, 1), h: unitDef(3600, 0, 0, 1), d: unitDef(86400, 0, 0, 1),
    Hz: unitDef(1, 0, 0, -1), N: unitDef(1, 1, 1, -2), Pa: unitDef(1, -1, 1, -2), J: unitDef(1, 2, 1, -2),
    W: unitDef(1, 2, 1, -3), C: unitDef(1, 0, 0, 1, 1), V: unitDef(1, 2, 1, -3, -1), Ohm: unitDef(1, 2, 1, -3, -2),
    S: unitDef(1, -2, -1, 3, 2), F: unitDef(1, -2, -1, 4, 2), T: unitDef(1, 0, 1, -2, -1), Wb: unitDef(1, 2, 1, -2, -1),
    H: unitDef(1, 2, 1, -2, -2), Gy: unitDef(1, 2, 0, -2), Sv: unitDef(1, 2, 0, -2),
    L: unitDef(1e-3, 3), M: unitDef(1e3, -3, 0, 0, 0, 0, 1), eV: unitDef(1.602176634e-19, 2, 1, -2),
    bar: unitDef(1e5, -1, 1, -2), atm: unitDef(101325, -1, 1, -2), u: unitDef(1.66053906660e-27, 0, 1),
    Da: unitDef(1.66053906660e-27, 0, 1), cal: unitDef(4.184, 2, 1, -2), b: unitDef(1e-28, 2)
  };
  UNIT_SYMBOLS["Ω"] = UNIT_SYMBOLS.Ohm;
  UNIT_SYMBOLS.deg = unitDef(Math.PI / 180);
  UNIT_SYMBOLS.angstrom = UNIT_SYMBOLS["\u00c5"] = unitDef(1e-10, 1);
  // Counted entities are dimensionless numbers (a parcel count, a photon count);
  // "mol/parcel" is therefore an amount per counted parcel.
  for (const noun of ["count", "parcel", "particle", "photon", "event", "cell", "molecule", "atom",
      "representative", "step", "substep", "tick", "iteration"])
    UNIT_SYMBOLS[noun] = UNIT_SYMBOLS[noun + "s"] = unitDef(1);
  // Symbols that take SI prefixes (cal, eV, L, M, g, ... but not min/h/d/%/1).
  const PREFIXABLE = new Set(["m", "g", "s", "A", "K", "mol", "cd", "Hz", "N", "Pa", "J", "W", "C", "V", "Ohm",
    "Ω", "S", "F", "T", "Wb", "H", "Gy", "Sv", "L", "M", "eV", "bar", "Da", "cal", "b"]);
  const PREFIXES = {Y: 1e24, Z: 1e21, E: 1e18, P: 1e15, T: 1e12, G: 1e9, M: 1e6, k: 1e3, h: 1e2, da: 1e1,
    d: 1e-1, c: 1e-2, m: 1e-3, u: 1e-6, "µ": 1e-6, n: 1e-9, p: 1e-12, f: 1e-15, a: 1e-18, z: 1e-21, y: 1e-24};
  const AFFINE = new Set(["degC", "°C", "degF", "°F", "C_deg"]);
  function unitSymbol(symbol, label) {
    if (AFFINE.has(symbol))
      throw new Error("Affine temperature unit needs an offset, not a factor: " + label);
    if (own(UNIT_SYMBOLS, symbol)) return UNIT_SYMBOLS[symbol];
    for (const prefix of Object.keys(PREFIXES).sort((a, b) => b.length - a.length)) {
      const rest = symbol.slice(prefix.length);
      if (symbol.startsWith(prefix) && rest && PREFIXABLE.has(rest))
        return {scale: PREFIXES[prefix] * UNIT_SYMBOLS[rest].scale, dims: UNIT_SYMBOLS[rest].dims};
    }
    throw new Error("Unknown unit symbol '" + symbol + "' in " + label);
  }
  function parseUnit(label) {
    requireText(label, "Unit label");
    const SUPERSCRIPTS = {"\u2070": "0", "\u00b9": "1", "\u00b2": "2", "\u00b3": "3", "\u2074": "4",
      "\u2075": "5", "\u2076": "6", "\u2077": "7", "\u2078": "8", "\u2079": "9", "\u207b": "-"};
    const normalized = label.replace(/[\u2070\u00b9\u00b2\u00b3\u2074-\u2079\u207b]+/g,
      run => "^" + Array.from(run).map(c => SUPERSCRIPTS[c]).join(""));
    const tokens = normalized.trim().split(/\s*(\/)\s*|\s*[*.· ]\s*/).filter(t => t !== undefined && t !== "");
    let scale = 1, sign = 1, expectFactor = true;
    const dims = DIMENSIONS.map(() => 0);
    for (const token of tokens) {
      if (token === "/") {
        if (expectFactor) throw new Error("Malformed unit label: " + label);
        sign = -1; expectFactor = true; continue;
      }
      const match = /^([^\^\d\-+]+|1)(?:\^?([+-]?\d+))?$/.exec(token);
      if (!match || (match[1] === "1" && match[2] !== undefined))
        throw new Error("Malformed unit factor '" + token + "' in " + label);
      const power = sign * (match[2] === undefined ? 1 : Number(match[2]));
      const unit = unitSymbol(match[1], label);
      scale *= Math.pow(unit.scale, power);
      unit.dims.forEach((d, i) => { dims[i] += d * power; });
      sign = 1; expectFactor = false;
    }
    if (expectFactor) throw new Error("Malformed unit label: " + label);
    return {label, scale, dims};
  }
  const sameDims = (a, b) => a.dims.every((d, i) => d === b.dims[i]);
  const sameScale = (a, b) => Math.abs(a.scale - b.scale) <= 1e-12 * Math.max(Math.abs(a.scale), Math.abs(b.scale));
  function describeDims(dims) {
    const text = DIMENSIONS.filter((_, i) => dims[i]).map(name => {
      const p = dims[DIMENSIONS.indexOf(name)];
      return p === 1 ? name : name + "^" + p;
    }).join(" ");
    return text || "1";
  }
  function conversionFactor(from, to) {
    const a = parseUnit(from), b = parseUnit(to);
    if (!sameDims(a, b))
      throw new Error("Incompatible units: " + from + " [" + describeDims(a.dims) + "] vs " + to + " [" + describeDims(b.dims) + "]");
    return a.scale / b.scale;
  }
  // Runtime catalog match (2026-11-17): a model's label matches the contract's when
  // the strings are equal or both parse to the same dimension AND scale (`Hz` vs
  // `1/s`, `N m` vs `J`). Nothing is converted, so a scale difference (`ms` vs `s`)
  // or an unparseable/affine label still mismatches; the reason names it.
  function unitMatch(expected, actual) {
    if (expected === actual) return {ok: true};
    let a, b;
    try { a = parseUnit(expected); b = parseUnit(actual); }
    catch (error) { return {ok: false, reason: "labels differ and do not both parse (" + error.message + ")"}; }
    if (!sameDims(a, b))
      return {ok: false, reason: "dimension " + describeDims(b.dims) + " vs " + describeDims(a.dims)};
    if (!sameScale(a, b))
      return {ok: false, reason: "same dimension but scale differs by factor " + (b.scale / a.scale) +
        "; the engine converts nothing"};
    return {ok: true};
  }
  const units = Object.freeze({
    parse(label) { const u = parseUnit(label); return {label: u.label, scale: u.scale, dims: u.dims.slice(),
      dimension: describeDims(u.dims)}; },
    compatible(a, b) { return sameDims(parseUnit(a), parseUnit(b)); },
    equivalent(a, b) { return unitMatch(a, b).ok; },
    factor: conversionFactor,
    convert(value, from, to) {
      if (!Number.isFinite(value)) throw new Error("Unit conversion requires a finite value");
      return value * conversionFactor(from, to);
    }
  });
  // Bind-time dimensional audit (opt-in `dimensional_check: true`): every declared
  // label must parse; `d_<f>_dt` outputs must equal unit(f)/s and `set_<f>` the
  // field unit (same dimension AND scale, since the engine integrates with dt in
  // seconds and converts nothing); `hazard_<channel>` must be exactly 1/s.
  function dimensionalAudit(contract, writable, coordinates) {
    const declared = {};
    for (const item of [...writable, ...contract.aux, ...contract.context, ...coordinates])
      declared[item.name] = parseUnit(item.unit);
    const checks = [];
    const second = parseUnit("s");
    const expectEqual = (feature, actual, expected, rule) => {
      const ok = sameDims(actual, expected) && sameScale(actual, expected);
      checks.push({feature, unit: actual.label, expected: describeDims(expected.dims), rule, ok});
      if (!ok) throw new Error("Dimensional mismatch for " + feature + ": " + actual.label + " [" +
        describeDims(actual.dims) + ", x" + actual.scale + "] but " + rule + " requires [" +
        describeDims(expected.dims) + ", x" + expected.scale + "]");
    };
    const outputs = contract.model_units ? contract.model_units.outputs : {};
    const inputs = contract.model_units ? contract.model_units.inputs : {};
    for (const label of Object.values(inputs)) parseUnit(label);
    const channelNames = new Set((contract.channels || []).map(c => c.name));
    for (const [name, label] of Object.entries(outputs)) {
      const actual = parseUnit(label);
      const rate = /^d_(.+)_dt$/.exec(name), assign = /^set_(.+)$/.exec(name), hazard = /^hazard_(.+)$/.exec(name);
      if (rate && own(declared, rate[1]) && writable.some(f => f.name === rate[1])) {
        const field = writable.find(f => f.name === rate[1]);
        const f = declared[rate[1]];
        if (field.capacity !== undefined) {
          // A capacity-weighted pair field's rate output is the exchanged quantity's flow.
          const c = declared[field.capacity];
          expectEqual(name, actual, {scale: c.scale * f.scale / second.scale,
            dims: f.dims.map((d, i) => d + c.dims[i] - second.dims[i])},
            "d_" + rate[1] + "_dt = unit(" + field.capacity + ") x unit(" + rate[1] + ")/s");
        } else
        expectEqual(name, actual, {scale: f.scale / second.scale, dims: f.dims.map((d, i) => d - second.dims[i])},
          "d_" + rate[1] + "_dt = unit(" + rate[1] + ")/s");
      } else if (assign && writable.some(f => f.name === assign[1])) {
        expectEqual(name, actual, declared[assign[1]], "set_" + assign[1] + " = unit(" + assign[1] + ")");
      } else if (hazard && contract.operation === "react") {
        if (!channelNames.has(hazard[1])) throw new Error("Hazard output names no declared channel: " + name);
        expectEqual(name, actual, parseUnit("1/s"), "hazard = 1/s");
      }
    }
    return {schema: "trech_process_dimensions_v1",
            declared: Object.fromEntries(Object.entries(declared).map(([k, u]) => [k, describeDims(u.dims)])),
            checks};
  }
  // Optional `energy_balance` (2026-11-28): coupled sensible/latent energy accounting for
  // continuous bindings. Each term converts a state change into energy through a per-element
  // aux quantity (heat capacity per kelvin, latent heat per unit of melt fraction, ...):
  // dH_i = sum_t per_unit_t[i] * (after_t[i] - before_t[i]). An optional `source` is the power
  // delivered per element (scope "element") or to the whole population (scope "total"): a
  // declared context value, or (2026-12-08) a declared aux array of per-element power, which
  // lets a reaction binding's reported heat feed a thermal binding. A proposal whose energy
  // change differs from source*dt by more than absolute_tolerance + relative_tolerance *
  // (gross exchange) is refused before commit, so an operator cannot melt a parcel without
  // paying its latent heat. It checks the engine's proposal against declared quantities; it
  // supplies no thermal or phase law.
  //
  // On a `react` binding (2026-12-08) the declaration names a per-element reaction enthalpy for
  // every channel (`channels: [{channel, enthalpy}]`, an aux energy per firing; positive
  // absorbs energy). The engine fires at most one channel per element and, asked with
  // `report_channels` (2026-12-09), names it (`elementChannels`); the binding books the named
  // channel's enthalpy and refuses a step whose element changed by anything but that channel's
  // delta. An engine that names no channel falls back to identifying it from the element's
  // integer delta, which is refused when two channels with that delta carry different
  // enthalpies. The step reports the energy each element absorbed
  // (negative: released) and per-channel firings and energy. With a `source`, endothermic
  // firings must be paid for: an element (or the population, scope "total") that absorbs more
  // than source*dt plus tolerance is refused as `energy_imbalance`. Exothermic heat is reported
  // for the caller to hand on; it is not an inequality's slack.
  // Lean pair: Trech.Methods.ReactionEnergy (formal/Trech/Methods/ReactionEnergy.lean) states that
  // the booked enthalpy is the fired channel's under bind's shared-delta and no-op rules, and
  // that a thermal step accepted against the reaction heat keeps total energy within tolerance.
  function energySource(spec, contract, target) {
    if (spec.source === undefined) return null;
    const item = contract.context.find(c => c.name === spec.source);
    const carrier = item ? null : contract.aux.find(a => a.name === spec.source);
    if (!item && !carrier)
      throw new Error("energy_balance source must be a declared context value or aux array: " + spec.source);
    const product = parseUnit((item || carrier).unit + " s");
    if (!sameDims(product, target)) throw new Error("energy_balance source is not a power: " + (item || carrier).unit);
    return {name: (item || carrier).name, kind: item ? "context" : "aux", factor: product.scale / target.scale};
  }
  function energyAudit(contract, writable, spatial) {
    const spec = contract.energy_balance;
    if (!spec || typeof spec !== "object" || Array.isArray(spec)) throw new Error("energy_balance must be an object");
    requireText(spec.unit, "energy_balance unit");
    const target = parseUnit(spec.unit);
    if (!sameDims(target, parseUnit("J"))) throw new Error("energy_balance unit is not an energy: " + spec.unit);
    const scope = spec.scope === undefined ? (spatial ? "total" : "element") : spec.scope;
    if (!["element", "total"].includes(scope)) throw new Error("energy_balance scope must be element or total");
    if (spatial && scope !== "total")
      throw new Error("energy_balance on a spatial binding balances the whole population (scope total)");
    const tolerance = (key, fallback) => {
      const value = spec[key] === undefined ? fallback : spec[key];
      if (!Number.isFinite(value) || value < 0) throw new Error("energy_balance " + key + " must be >= 0");
      return value;
    };
    const relative = tolerance("relative_tolerance", 1e-9), absolute = tolerance("absolute_tolerance", 0);
    const source = energySource(spec, contract, target);
    if (spatial && source && source.kind === "aux")
      throw new Error("energy_balance on a spatial binding takes a context source, not an aux array");
    if (contract.operation === "react") {
      if (spec.terms !== undefined) throw new Error("energy_balance on a react binding declares channels, not terms");
      if (!Array.isArray(spec.channels) || !spec.channels.length)
        throw new Error("energy_balance on a react binding needs a reaction enthalpy per channel");
      const enthalpies = {};
      for (const entry of spec.channels) {
        const channel = contract.channels.find(c => entry && c.name === entry.channel);
        if (!channel) throw new Error("energy_balance channel is not a declared channel: " + (entry && entry.channel));
        if (own(enthalpies, channel.name)) throw new Error("Duplicate energy_balance channel: " + channel.name);
        const carrier = contract.aux.find(a => a.name === entry.enthalpy);
        if (!carrier) throw new Error("energy_balance enthalpy must be a declared aux array: " + entry.enthalpy);
        const unit = parseUnit(carrier.unit);
        if (!sameDims(unit, target))
          throw new Error("energy_balance enthalpy " + carrier.name + " is not an energy per firing: " + carrier.unit);
        enthalpies[channel.name] = {channel: channel.name, enthalpy: carrier.name, factor: unit.scale / target.scale};
      }
      const missing = contract.channels.filter(c => !own(enthalpies, c.name)).map(c => c.name);
      if (missing.length) throw new Error("energy_balance needs a reaction enthalpy for every channel: " + missing.join(", "));
      // Channels with the same delta are indistinguishable from the change alone. The engine names
      // the fired channel, so they may differ in enthalpy; only the delta fallback refuses them.
      const key = channel => writable.map(f => channel.delta[f.name] || 0).join(",");
      const zero = writable.map(() => 0).join(",");
      for (const a of contract.channels)
        if (key(a) === zero) throw new Error("energy_balance channel changes no species: " + a.name);
      return {unit: spec.unit, scope, relative, absolute, channels: contract.channels.map(c => enthalpies[c.name]),
        source, kind: "reaction"};
    }
    if (!Array.isArray(spec.terms) || !spec.terms.length) throw new Error("energy_balance needs terms");
    if (spec.channels !== undefined) throw new Error("energy_balance channels apply to react bindings");
    const seen = new Set();
    const terms = spec.terms.map(term => {
      const field = writable.find(f => term && f.name === term.field);
      const carrier = contract.aux.find(a => term && a.name === term.per_unit);
      if (!field) throw new Error("energy_balance term field is not a state field: " + (term && term.field));
      if (!carrier) throw new Error("energy_balance per_unit must be a declared aux array: " + term.per_unit);
      if (seen.has(field.name)) throw new Error("Duplicate energy_balance term: " + field.name);
      seen.add(field.name);
      const product = parseUnit(field.unit + " " + carrier.unit);
      if (!sameDims(product, target))
        throw new Error("energy_balance term " + field.name + " gives " + describeDims(product.dims) +
          ", not energy (" + field.unit + " x " + carrier.unit + ")");
      // `carried`: the engine exchanges this term's energy between pair members through the
      // field's declared capacity, so the exchange itself keeps it (to rounding).
      return {field: field.name, per_unit: carrier.name, factor: product.scale / target.scale,
        ...(spatial ? {carried: field.capacity === carrier.name} : {})};
    });
    return {unit: spec.unit, scope, relative, absolute, terms, source, kind: "terms"};
  }
  function suppliedEnergy(energy, aux, context, dt, count) {
    const supplied = new Float64Array(count);
    if (!energy.source) return supplied;
    for (let i = 0; i < count; i++)
      supplied[i] = (energy.source.kind === "aux" ? aux[energy.source.name][i] : context[energy.source.name]) *
        dt * energy.source.factor;
    return supplied;
  }
  function energyResidual(energy, before, after, aux, context, dt) {
    const count = before[energy.terms[0].field].length;
    const supplied = suppliedEnergy(energy, aux, context, dt, count);
    // A context source is one power: per element, or once for the whole population.
    const totalSupplied = !energy.source ? 0 : energy.source.kind === "aux" ?
      supplied.reduce((sum, value) => sum + value, 0) : supplied[0] || 0;
    const change = new Float64Array(count), gross = new Float64Array(count);
    for (const term of energy.terms)
      for (let i = 0; i < count; i++) {
        const dH = term.factor * aux[term.per_unit][i] * (after[term.field][i] - before[term.field][i]);
        change[i] += dH; gross[i] += Math.abs(dH);
      }
    let maxResidual = 0, violation = -1, element = -1, totalChange = 0, totalGross = 0;
    for (let i = 0; i < count; i++) {
      totalChange += change[i]; totalGross += gross[i];
      if (energy.scope !== "element") continue;
      const residual = Math.abs(change[i] - supplied[i]);
      const allowed = energy.absolute + energy.relative * Math.max(gross[i], Math.abs(supplied[i]));
      maxResidual = Math.max(maxResidual, residual);
      if (residual > allowed && residual > violation) { violation = residual; element = i; }
    }
    if (energy.scope === "total") {
      const residual = Math.abs(totalChange - totalSupplied);
      const allowed = energy.absolute + energy.relative * Math.max(totalGross, Math.abs(totalSupplied));
      return {ok: residual <= allowed, residual, gross: totalGross, element: null};
    }
    return {ok: element < 0, residual: element < 0 ? maxResidual : violation, gross: totalGross,
      element: element < 0 ? null : element};
  }
  // Reaction enthalpy of a react step: take each element's fired channel from the engine's
  // `elementChannels` (or, from an engine that names none, identify it from the element's
  // delta), sum the declared enthalpies and compare absorbed energy with the declared source.
  function reactionEnergy(energy, contract, writable, before, after, aux, context, dt, named) {
    const count = before[writable[0].name].length;
    const supplied = suppliedEnergy(energy, aux, context, dt, count);
    const totalSupplied = !energy.source ? 0 : energy.source.kind === "aux" ?
      supplied.reduce((sum, value) => sum + value, 0) : supplied[0] || 0;
    const keyOf = channel => writable.map(f => channel.delta[f.name] || 0).join(",");
    const byDelta = new Map(), indexOf = new Map();
    contract.channels.forEach((channel, index) => {
      indexOf.set(channel.name, index);
      if (!byDelta.has(keyOf(channel))) byDelta.set(keyOf(channel), index);
    });
    if (named !== undefined && (!Array.isArray(named) || named.length !== count))
      return {error: "Engine elementChannels must name one channel or null per element"};
    const absorbed = new Array(count).fill(0);
    const perChannel = Object.fromEntries(contract.channels.map(c => [c.name, {fired: 0, energy: 0}]));
    let total = 0, gross = 0, released = 0, uptake = 0, excess = 0, element = -1, worst = 0;
    for (let i = 0; i < count; i++) {
      const delta = writable.map(f => after[f.name][i] - before[f.name][i]);
      const unchanged = delta.every(d => d === 0);
      let index;
      if (named !== undefined) {
        if (named[i] === null) {
          if (!unchanged)
            return {error: "Element " + i + " changed by " + delta.join(",") + " but the engine names no fired channel"};
          continue;
        }
        index = indexOf.get(named[i]);
        if (index === undefined) return {error: "Engine named an undeclared channel at element " + i + ": " + named[i]};
        if (keyOf(contract.channels[index]) !== delta.join(","))
          return {error: "Element " + i + " changed by " + delta.join(",") + ", not by its named channel " + named[i]};
      } else {
        if (unchanged) continue;
        index = byDelta.get(delta.join(","));
        if (index === undefined)
          return {error: "Element " + i + " changed by a delta that is no declared channel: " + delta.join(",")};
        const rival = contract.channels.find((c, j) => j !== index && keyOf(c) === delta.join(",") &&
          energy.channels[j].enthalpy !== energy.channels[index].enthalpy);
        if (rival)
          return {error: "The engine named no fired channel, and channels " + contract.channels[index].name + " and " +
            rival.name + " share element " + i + "'s delta but not an enthalpy"};
      }
      const entry = energy.channels[index];
      const dH = entry.factor * aux[entry.enthalpy][i];
      absorbed[i] = dH;
      perChannel[entry.channel].fired += 1;
      perChannel[entry.channel].energy += dH;
      total += dH; gross += Math.abs(dH);
      if (dH > 0) uptake += dH; else released -= dH;
    }
    if (energy.source) {
      if (energy.scope === "element") {
        for (let i = 0; i < count; i++) {
          const over = absorbed[i] - supplied[i];
          const allowed = energy.absolute + energy.relative * Math.max(Math.abs(absorbed[i]), Math.abs(supplied[i]));
          worst = Math.max(worst, over);
          if (over > allowed && over > excess) { excess = over; element = i; }
        }
      } else {
        const over = total - totalSupplied;
        const allowed = energy.absolute + energy.relative * Math.max(gross, Math.abs(totalSupplied));
        worst = over;
        if (over > allowed) excess = over;
      }
    }
    return {ok: excess <= 0, excess: Math.max(0, worst), element: element < 0 ? null : element,
      absorbed, perChannel, total, gross, released, uptake, attribution: named !== undefined ? "engine" : "delta",
      supplied: energy.source ? totalSupplied : null};
  }
  function bind(definition) {
    const contract = copy(definition);
    if (!contract || !["evolve", "react", "interact"].includes(contract.operation))
      throw new Error("Process operation must be evolve, react or interact");
    const spatial = contract.operation === "interact";
    if (contract.schema !== undefined && contract.schema !== "trech_process_operator_v1")
      throw new Error("Unsupported process operator contract schema");
    for (const key of ["id", "operator_role"]) requireText(contract[key], key);
    const kinds = contract.element_kinds;
    if (kinds !== undefined) {
      if (contract.element_kind !== undefined || !kinds || typeof kinds !== "object" || Array.isArray(kinds))
        throw new Error("Declare scalar element_kind or per-element element_kinds");
      requireText(kinds.field, "Material kind field");
      if (kinds.field.includes("\0") || ["__proto__", "constructor", "prototype"].includes(kinds.field) ||
          !Array.isArray(kinds.allowed) || !kinds.allowed.length || new Set(kinds.allowed).size !== kinds.allowed.length)
        throw new Error("Invalid material kind declaration");
      for (const kind of kinds.allowed) {
        requireText(kind, "Allowed material kind");
        if (kind.includes("\0")) throw new Error("Material kind cannot contain NUL");
      }
    } else requireText(contract.element_kind, "element_kind");
    let declaredKinds = kinds ? kinds.allowed : [contract.element_kind];
    if (spatial && kinds) {
      // Match C++ UTF-8 lexical ordering, including non-BMP material names.
      for (const kind of declaredKinds)
        if (kind.includes("|") || Array.from(kind).some(c => c.codePointAt(0) >= 0xd800 && c.codePointAt(0) <= 0xdfff))
          throw new Error("Pair member kinds cannot contain | or unpaired surrogates");
      const compare = (a, b) => {
        const aa = Array.from(a), bb = Array.from(b);
        for (let i = 0; i < Math.min(aa.length, bb.length); i++) {
          const difference = aa[i].codePointAt(0) - bb[i].codePointAt(0);
          if (difference) return difference;
        }
        return aa.length - bb.length;
      };
      const members = declaredKinds.slice().sort(compare);
      declaredKinds = members.flatMap((a, i) => members.slice(i).map(b => a + "|" + b));
    }
    if (contract.model_artifacts !== undefined) {
      if (!Array.isArray(contract.model_artifacts) || !contract.model_artifacts.length)
        throw new Error("Model artifact pins must be a nonempty array");
      const names = new Set();
      for (const artifact of contract.model_artifacts) {
        if (!artifact || typeof artifact !== "object") throw new Error("Invalid model artifact pin");
        requireText(artifact.name, "Model artifact name");
        if (names.has(artifact.name) || typeof artifact.content_id !== "string" ||
            !/^(fnv1a64:[0-9a-f]{16}|sha256:[0-9a-f]{64})$/.test(artifact.content_id)) throw new Error("Invalid model artifact pin");
        names.add(artifact.name);
      }
    }
    if (!contract.provenance) throw new Error("Process provenance must be explicit");
    requireText(contract.provenance.basis, "Process provenance basis");
    contract.schema = "trech_process_operator_v1";
    contract.aux = contract.aux || [];
    contract.context = contract.context || [];
    const writable = contract.operation !== "react" ? contract.fields : contract.species;
    declarations(writable, "state", true);
    declarations(contract.aux, "aux", false);
    declarations(contract.context, "context", false);
    if (kinds && [...writable, ...contract.aux, ...contract.context].some(item => item.name === kinds.field))
      throw new Error("Material kind field must be separate from numeric declarations");
    if (contract.aux.some(a => writable.some(f => f.name === a.name)))
      throw new Error("Process state and aux names must be disjoint");
    let coordinates = [];
    if (spatial) {
      const geometry = contract.spatial;
      if (!geometry || typeof geometry !== "object" || Array.isArray(geometry) ||
          !geometry.axes || Object.keys(geometry.axes).sort().join(",") !== "x,y,z" ||
          !Number.isFinite(geometry.cutoff) || geometry.cutoff <= 0 ||
          (geometry.max_pairs !== undefined && (!Number.isSafeInteger(geometry.max_pairs) || geometry.max_pairs <= 0)))
        throw new Error("Spatial binding requires x/y/z axes, positive cutoff and optional positive integer max_pairs");
      // What an empty neighbourhood means is domain knowledge, so it is declared:
      // "block" (default) keeps the step blocked; "complete" commits a recorded
      // no-op that advances the process clock with state unchanged.
      if (geometry.empty_neighbourhood !== undefined && !["block", "complete"].includes(geometry.empty_neighbourhood))
        throw new Error("Spatial empty_neighbourhood must be \"block\" or \"complete\"");
      requireText(geometry.unit, "Spatial coordinate unit");
      coordinates = ["x", "y", "z"].map(axis => ({name: geometry.axes[axis], unit: geometry.unit}));
      declarations(coordinates, "coordinate", true);
      if (coordinates.some(c => [...writable, ...contract.aux, ...contract.context].some(f => f.name === c.name) ||
          (kinds && c.name === kinds.field)))
        throw new Error("Spatial coordinates must be separate read-only state arrays");
      for (const field of writable)
        if (!["antisymmetric", "symmetric"].includes(field.symmetry))
          throw new Error("Pair fields require explicit symmetry");
      // Optional per-field `capacity` (2026-12-16): a declared aux array whose product with
      // the field is the quantity the pair exchanges (heat capacity for a temperature, volume
      // for a concentration). The engine then divides each member's net receipt by its own
      // capacity, so sum(capacity x field) is what the exchange keeps between unequal members.
      for (const field of writable) {
        if (field.capacity === undefined) continue;
        if (field.symmetry !== "antisymmetric")
          throw new Error("Pair field capacity applies to an antisymmetric (exchanged) field: " + field.name);
        const carrier = contract.aux.find(a => a.name === field.capacity);
        if (!carrier) throw new Error("Pair field capacity must be a declared aux array: " + field.capacity);
        if (carrier.min !== undefined && carrier.min < 0)
          throw new Error("Pair field capacity cannot be declared negative: " + field.capacity);
      }
      // Optional per-field `bounds` (2026-12-16): "clamp" (default) clamps each member to its
      // min/max, which destroys or creates whatever the clamp cuts off an exchange, so a carried
      // energy_balance refuses the step. "limit" asks the engine to scale the exchange instead
      // (a Zalesak limiter): no member crosses a bound and the exchanged quantity is kept.
      for (const field of writable)
        if (field.bounds === "limit" && field.symmetry !== "antisymmetric")
          throw new Error("Pair field bounds \"limit\" applies to an antisymmetric (exchanged) field: " + field.name);
      // Persistent topology has a distinct pair-state commit contract; do not silently ignore it.
      for (const name of ["links", "pair_fields", "pair_state"])
        if (contract[name] !== undefined) throw new Error("Spatial process binding does not support " + name);
    } else if (contract.spatial !== undefined) throw new Error("Spatial declaration requires interact");
    if (!spatial && writable.some(f => f.capacity !== undefined))
      throw new Error("Field capacity applies to interact (pair exchange) bindings");
    for (const field of writable)
      if (field.bounds !== undefined && !["clamp", "limit"].includes(field.bounds))
        throw new Error("Field bounds must be \"clamp\" or \"limit\": " + field.name);
    if (!spatial && writable.some(f => f.bounds === "limit"))
      throw new Error("Field bounds \"limit\" applies to interact (pair exchange) bindings");
    // Whether an EMPTY population (every state array has zero elements) means
    // "nothing to change" is domain knowledge, so it is declared: "block"
    // (default) keeps the empty step invalid; "complete" commits a recorded no-op
    // once the engine confirms complete operator selection with zero inference.
    // Per-element kinds have no kind to select over zero elements: not supported.
    if (contract.empty_population !== undefined) {
      if (!["block", "complete"].includes(contract.empty_population))
        throw new Error("empty_population must be \"block\" or \"complete\"");
      if (spatial || kinds)
        throw new Error("empty_population applies to scalar-kind evolve/react bindings only");
    }
    const emptyCompletes = contract.empty_population === "complete";
    if (contract.model_units !== undefined) {
      unitMaps(contract.model_units);
      const {inputs, outputs} = contract.model_units;
      for (const [name, unit] of Object.entries(inputs))
        if (own(outputs, name) && outputs[name] !== unit)
          throw new Error("Conflicting intermediate unit: " + name);
      const memberUnits = spatial ? [...writable, ...contract.aux].flatMap(f =>
        ["a_", "b_"].map(prefix => ({name: prefix + f.name, unit: f.unit}))) : [...writable, ...contract.aux];
      const geometryUnits = spatial ? ["r", "dx", "dy", "dz", "ux", "uy", "uz"].map(name =>
        ({name, unit: name.startsWith("u") ? "1" : contract.spatial.unit})) : [];
      for (const item of [...memberUnits, ...geometryUnits, ...contract.context, {name: "dt", unit: "s"}])
        for (const map of [inputs, outputs])
          if (own(map, item.name) && map[item.name] !== item.unit)
            throw new Error("Conflicting process feature unit: " + item.name);
    }
    let dimensions = null;
    if (contract.dimensional_check !== undefined) {
      if (typeof contract.dimensional_check !== "boolean") throw new Error("dimensional_check must be boolean");
    }
    if (contract.operation === "react" &&
        (!Array.isArray(contract.channels) || !contract.channels.length ||
         !Array.isArray(contract.conservation) || !contract.conservation.length))
      throw new Error("Discrete processes require channels and conservation");
    if (contract.operation === "react") {
      const names = new Set(writable.map(f => f.name));
      for (const [label, items, property] of [["channel", contract.channels, "delta"],
          ["conservation", contract.conservation, "coefficients"]]) {
        const seen = new Set();
        for (const item of items) {
          requireText(item.name, label + " name");
          const vector = item[property];
          if (seen.has(item.name) || !vector || typeof vector !== "object" || Array.isArray(vector) ||
              !Object.keys(vector).length || Object.entries(vector).some(([key, n]) => !names.has(key) || !Number.isSafeInteger(n)))
            throw new Error("Invalid process " + label + ": " + item.name);
          seen.add(item.name);
        }
      }
      for (const vector of contract.conservation)
        for (const channel of contract.channels) {
          const balance = writable.reduce((sum, f) => exactSum(sum,
            vector.coefficients[f.name] || 0, channel.delta[f.name] || 0), 0);
          if (balance !== 0) throw new Error("Channel violates conservation: " + channel.name);
        }
    }
    if (contract.dimensional_check === true) dimensions = dimensionalAudit(contract, writable, coordinates);
    const energy = contract.energy_balance !== undefined ? energyAudit(contract, writable, spatial) : null;
    function totals(state, count) {
      return contract.conservation.map(vector => Array.from({length: count}, (_, i) =>
        writable.reduce((sum, field) => exactSum(sum,
          vector.coefficients[field.name] || 0, state[field.name][i]), 0)));
    }
    function arrays(state, items, count, discrete, allowEmpty = false) {
      const result = {};
      for (const item of items) {
        const values = state[item.name];
        if (!Array.isArray(values) || (!values.length && !allowEmpty) || (count !== null && values.length !== count))
          throw new Error("Invalid process array: " + item.name);
        count = values.length;
        if (Array.from(values).some(v => !Number.isFinite(v) || (discrete && (!Number.isSafeInteger(v) || v < 0)) ||
            (item.min !== undefined && v < item.min) || (item.max !== undefined && v > item.max)))
          throw new Error("Invalid process values: " + item.name);
        result[item.name] = values.slice();
      }
      return result;
    }
    function advance(ctx, state, dt, values = {}) {
      if (!Number.isFinite(dt) || dt <= 0) throw new Error("Process dt must be positive seconds");
      let artifacts;
      const failure = (code, message, engine = null, ran = false) => {
        // Strict mode is the expected state of a strict run; every other code means the
        // engine operator did not advance this process and the state was not committed.
        trace.count(contract.id + "." + code);
        trace[code === "strict_disabled" ? "debug" : "info"]("process not advanced: " + code,
          {contract: contract.id, operation: contract.operation, operator_role: contract.operator_role,
           code, message, engine_ran: !!(engine && engine.ran)});
        return {ran, accepted: false, contract_id: contract.id, error: {code, message}, engine,
          ...(artifacts ? {artifacts: copy(artifacts)} : {})};
      };
      if (!ctx.runtime || ctx.runtime.mode !== "predictive")
        return failure("strict_disabled", "Process inference requires predictive mode");
      if (typeof ctx[contract.operation] !== "function")
        return failure("operator_unavailable", "Engine operation unavailable: " + contract.operation);
      if (!values || typeof values !== "object" || Array.isArray(values))
        return failure("invalid_context", "Process context must be an object");
      const context = {};
      for (const item of contract.context) {
        if (!own(values, item.name)) return failure("missing_context", "Missing process context: " + item.name);
        const value = values[item.name];
        if (!Number.isFinite(value) || (item.min !== undefined && value < item.min) ||
            (item.max !== undefined && value > item.max))
          return failure("invalid_context", "Invalid process context: " + item.name);
        context[item.name] = value;
      }
      let proposed, aux, balances, elementKinds, positions;
      try {
        proposed = arrays(state, writable, null, contract.operation === "react", emptyCompletes);
        aux = arrays(state, contract.aux, proposed[writable[0].name].length, false, emptyCompletes);
        for (const field of writable)
          if (field.capacity !== undefined && aux[field.capacity].some(c => !(c > 0)))
            throw new Error("Pair field capacity must be positive on every element: " + field.capacity);
        if (spatial) {
          const values = arrays(state, coordinates, proposed[writable[0].name].length, false);
          positions = Object.fromEntries(["x", "y", "z"].map(axis => [axis, values[contract.spatial.axes[axis]]]));
        }
        if (kinds) {
          elementKinds = state[kinds.field];
          if (!Array.isArray(elementKinds) || elementKinds.length !== proposed[writable[0].name].length ||
              Array.from(elementKinds).some(kind => !kinds.allowed.includes(kind)))
            throw new Error("Invalid per-element material kinds: " + kinds.field);
          elementKinds = elementKinds.slice();
        }
        if (contract.operation === "react") balances = totals(proposed, proposed[writable[0].name].length);
      } catch (error) { return failure("invalid_binding", error.message); }
      if (contract.model_artifacts || contract.model_units) {
        if (typeof ctx.operatorCatalog !== "function")
          return failure("catalog_unavailable", "Process capability checks require an engine operator catalog");
        try {
          const catalog = ctx.operatorCatalog();
          if (!catalog || catalog.schema !== "trech_operator_catalog_v1" || !Array.isArray(catalog.operators))
            return failure("catalog_unavailable", "Invalid engine operator catalog");
          // Check the entire loaded role/kind group, including additions. Keep
          // contextual selection and required-input checks inside the engine.
          const group = catalog.operators.filter(m => m.loaded && m.operator_role === contract.operator_role &&
            declaredKinds.includes(m.element_kind));
          artifacts = group.map(m => ({name: m.name, content_id: m.content_id,
            ...(m.sha256 ? {sha256: m.sha256} : {})}));
          if (contract.model_artifacts && (artifacts.length !== contract.model_artifacts.length || contract.model_artifacts.some(pin =>
              !artifacts.some(m => m.name === pin.name &&
                (pin.content_id.startsWith("sha256:") ? "sha256:" + m.sha256 : m.content_id) === pin.content_id))))
            return failure("artifact_mismatch", "Loaded operator group differs from process model artifact pins");
          if (contract.model_units) {
            for (const kind of declaredKinds) {
              const materialGroup = group.filter(m => m.element_kind === kind);
              if (!materialGroup.length) return failure("unit_metadata_missing", "No loaded operator group for unit checks: " + kind);
              const seen = {inputs: new Set(), outputs: new Set()};
              for (const model of materialGroup) {
                try { unitMaps(model.feature_units); }
                catch (_) { return failure("unit_metadata_missing", "Missing complete model units: " + model.name); }
                for (const side of ["inputs", "outputs"]) {
                  const names = model[side], actual = model.feature_units[side], expected = contract.model_units[side];
                  if (!Array.isArray(names) || names.length !== Object.keys(actual).length ||
                      names.some(name => !own(actual, name)))
                    return failure("unit_metadata_missing", "Incomplete model units: " + model.name);
                  for (const name of names) {
                    if (!own(expected, name))
                      return failure("unit_mismatch", "Model unit differs from process contract: " + model.name + "/" + side + "/" + name +
                        " (not declared by the contract)");
                    const match = unitMatch(expected[name], actual[name]);
                    if (!match.ok)
                      return failure("unit_mismatch", "Model unit differs from process contract: " + model.name + "/" + side + "/" + name +
                        " (" + actual[name] + " vs " + expected[name] + ": " + match.reason + ")");
                    seen[side].add(name);
                  }
                }
              }
              for (const side of ["inputs", "outputs"])
                if (Object.keys(contract.model_units[side]).some(name => !seen[side].has(name)))
                  return failure("unit_mismatch", "Loaded operator group omits declared " + side);
            }
          }
        } catch (error) { return failure("catalog_unavailable", String((error && error.message) || error)); }
      }
      // Only a declared-complete binding reaches here with zero elements.
      const emptyStep = emptyCompletes && proposed[writable[0].name].length === 0;
      const spec = {dt, state: proposed, aux, context,
        operator_role: contract.operator_role, element_kind: kinds ? elementKinds : contract.element_kind,
        ...(kinds || spatial || emptyStep ? {require_complete_selection: true} : {}),
        ...(emptyStep ? {report_empty_population: true} : {})};
      if (contract.operation !== "react")
        spec.fields = writable.map(({name, min, max, symmetry, capacity, bounds}) => ({name,
          ...(spatial ? {symmetry} : {}), ...(capacity !== undefined ? {capacity} : {}),
          ...(bounds === "limit" ? {bounds} : {}),
          ...(min !== undefined ? {min} : {}), ...(max !== undefined ? {max} : {})}));
      else Object.assign(spec, {species: writable.map(f => f.name),
        channels: copy(contract.channels), conservation: copy(contract.conservation),
        ...(energy && energy.kind === "reaction" ? {report_channels: true} : {})});
      if (spatial) Object.assign(spec, {positions, cutoff: contract.spatial.cutoff,
        ...(contract.spatial.max_pairs !== undefined ? {max_pairs: contract.spatial.max_pairs} : {})});
      let engine;
      try { engine = ctx[contract.operation](spec); }
      catch (error) { return failure("operator_exception", String((error && error.message) || error)); }
      if (!engine || !engine.ran) {
        // Only the engine's explicit empty-pair verdict, after complete selection and an
        // untruncated search, may complete; every other non-run stays blocked.
        if (spatial && contract.spatial.empty_neighbourhood === "complete" && engine &&
            engine.blockedReason === "no_pairs" && engine.pairCount === 0 && engine.inferenceCount === 0 &&
            !engine.neighborPairsTruncated && engine.selection && engine.selection.status === "selected")
          return trace.count(contract.id + ".no_op"), {ran: false, accepted: true, no_op: "empty_neighbourhood", contract_id: contract.id,
            error: null, engine, ...(artifacts ? {artifacts: copy(artifacts)} : {})};
        // Likewise only the explicit zero-element verdict, for a declared empty population.
        if (emptyStep && engine && engine.blockedReason === "no_elements" && engine.elementCount === 0 &&
            engine.inferenceCount === 0 && engine.drawCount === 0 &&
            engine.selection && engine.selection.status === "selected")
          return trace.count(contract.id + ".no_op"), {ran: false, accepted: true, no_op: "empty_population", contract_id: contract.id,
            error: null, engine, ...(artifacts ? {artifacts: copy(artifacts)} : {})};
        return failure("operator_blocked", "Required operator unavailable, ambiguous or missing inputs; no fallback law", engine);
      }
      try {
        if (spatial && engine.neighborPairsTruncated)
          throw new Error("Spatial neighbour search truncated; incomplete proposal not committed");
        const count = state[writable[0].name].length;
        arrays(proposed, writable, count, contract.operation === "react");
        if (contract.operation === "react") {
          const after = totals(proposed, count);
          for (let v = 0; v < balances.length; v++)
            if (balances[v].some((n, i) => n !== after[v][i]))
              throw new Error("Process violated conservation: " + contract.conservation[v].name);
        }
      } catch (error) { return failure("invalid_proposal", error.message, engine, true); }
      let balance = null, reaction = null;
      if (energy && energy.kind === "reaction") {
        reaction = reactionEnergy(energy, contract, writable, state, proposed, aux, context, dt,
          engine.elementChannels === undefined || engine.elementChannels === null ? undefined : engine.elementChannels);
        if (reaction.error) return failure("invalid_proposal", reaction.error, engine, true);
        if (!reaction.ok)
          return failure("energy_imbalance", "Reaction enthalpy exceeds the declared source" +
            (reaction.element === null ? "" : " at element " + reaction.element) + " by " +
            reaction.excess + " " + energy.unit, engine, true);
      } else if (energy) {
        balance = energyResidual(energy, state, proposed, aux, context, dt);
        if (!balance.ok)
          return failure("energy_imbalance", "Process violated energy balance" +
            (balance.element === null ? "" : " at element " + balance.element) + ": residual " +
            balance.residual + " " + energy.unit, engine, true);
      }
      for (const field of writable) state[field.name] = proposed[field.name].slice();
      trace.count(contract.id + ".advanced");
      if (trace.enabled("debug"))
        trace.debug("process advanced by engine operator", {contract: contract.id, operation: contract.operation,
          operator_role: contract.operator_role, elements: state[writable[0].name].length,
          inferences: engine.inferenceCount, selection: engine.selection ? engine.selection.status : null});
      return {ran: true, accepted: true, contract_id: contract.id, error: null, engine,
        ...(balance ? {energy: {scope: energy.scope, unit: energy.unit, max_residual: balance.residual,
          gross_exchange: balance.gross,
          // Between elements, every joule moved is lost by one member and gained by another.
          ...(spatial ? {transported: balance.gross / 2} : {})}} : {}),
        // How much the engine's limiter held back a `bounds: "limit"` exchange this step.
        ...(engine.limitedExchanges !== undefined ? {limited: {exchanges: engine.limitedExchanges,
          min_factor: engine.minLimitFactor}} : {}),
        ...(reaction ? {energy: {scope: energy.scope, unit: energy.unit, absorbed: reaction.absorbed,
          net_absorbed: reaction.total, uptake: reaction.uptake, released: reaction.released,
          per_channel: reaction.perChannel, supplied: reaction.supplied, max_excess: reaction.excess,
          attribution: reaction.attribution}} : {}),
        ...(artifacts ? {artifacts: copy(artifacts)} : {})};
    }
    trace.debug("process contract bound", {contract: contract.id, operation: contract.operation,
      operator_role: contract.operator_role, element_kind: contract.element_kind || null,
      spatial: !!spatial, dimensional_check: !!dimensions});
    const bound = {contract: copy(contract), advance};
    if (dimensions) bound.dimensions = copy(dimensions);
    if (energy) bound.energy = copy(energy);
    return bound;
  }
  globalThis.TRECH_PROCESS_OPERATORS = {bind, units};
})();
