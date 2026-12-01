// Calibrated per-bin prediction intervals (MC-free, no extra model fits).
//
// Method: split-conformal on cross-validation residuals. Every training sample gets one
// out-of-fold prediction from the ranking k-fold CV; for each output bin the half-width is the
// finite-sample conformal quantile of |truth - prediction| over those n residuals,
// rank ceil((n + 1) * coverage). `prediction +/- half_width` then targets marginal per-bin
// coverage `coverage` for an exchangeable new sample. The out-of-fold models see (k-1)/k of the
// training split, so the widths are slightly conservative for the final refit model. They are
// graded, never assumed: coverage is measured on the untouched test split and on out-of-group
// predictions (leave-one-family/chemical-group-out), where exchangeability does not hold.
//
// Normalized (input-conditional) variant, 2026-12-01: the score is |truth - prediction| divided
// by a difficulty scale sigma_j(x) = offset_j + |prediction_j(x)|, with offset_j the bin's mean
// absolute calibration residual. The half-width at a new prediction is quantile_j * sigma_j(x),
// so a bin predicted near zero gets a narrow band and a strong predicted line a wide one, at the
// same marginal coverage guarantee. The scale needs only the prediction, so the engine computes
// it per prediction from the model's `prediction_interval.normalized` block.
(function (root) {
  'use strict';
  const S = root.TRECH_SPECTRA = root.TRECH_SPECTRA || {};

  // Conformal quantile of non-negative scores. Returns {value, capped}; `capped` means the
  // finite-sample rank exceeds n, so the largest score is used and the nominal coverage is not
  // guaranteed (too few calibration samples for the requested level).
  function conformalQuantile(scores, coverage) {
    if (!scores.length) return {value: null, capped: true};
    const sorted = scores.slice().sort((a, b) => a - b), n = sorted.length;
    const rank = Math.ceil((n + 1) * coverage);
    return rank > n ? {value: sorted[n - 1], capped: true} : {value: sorted[rank - 1], capped: false};
  }

  // truth/pred: arrays of equal-length vectors. Returns per-bin half-widths.
  function calibrate(truth, pred, coverage) {
    if (!(coverage > 0 && coverage < 1)) throw new Error('coverage must lie in (0, 1)');
    if (!truth.length || truth.length !== pred.length) throw new Error('calibration needs paired predictions');
    const m = truth[0].length, halfWidth = [];
    let capped = false;
    for (let j = 0; j < m; j++) {
      const q = conformalQuantile(truth.map((t, i) => Math.abs(t[j] - pred[i][j])), coverage);
      halfWidth.push(q.value);
      capped = capped || q.capped;
    }
    return {coverage, n: truth.length, half_width: halfWidth, capped};
  }

  // Empirical coverage of `pred +/- halfWidth`: per cell (sample, bin), per bin, and the stricter
  // fraction of samples whose every bin is covered (simultaneous; expected well below nominal).
  // `halfWidth` is a per-bin array, or a function (sample index, bin) -> half-width.
  function coverage(truth, pred, halfWidth) {
    const widthAt = typeof halfWidth === 'function' ? halfWidth : (i, j) => halfWidth[j];
    const n = truth.length, m = n ? truth[0].length : (halfWidth.length || 0), perBin = new Array(m).fill(0);
    let cells = 0, whole = 0;
    for (let i = 0; i < n; i++) {
      let all = true;
      for (let j = 0; j < m; j++) {
        const inside = Math.abs(truth[i][j] - pred[i][j]) <= widthAt(i, j);
        if (inside) { cells++; perBin[j]++; } else all = false;
      }
      if (all) whole++;
    }
    const minBin = n ? Math.min.apply(null, perBin) / n : null;
    return {n, cells: n ? cells / (n * m) : null, min_bin: minBin, samples_all_bins: n ? whole / n : null};
  }

  function meanWidth(halfWidth) { return 2 * halfWidth.reduce((a, b) => a + b, 0) / halfWidth.length; }

  // Interval bounds for one prediction vector; `floor` clips the lower bound at a physical floor
  // (spectrum targets are non-negative), which never changes coverage of non-negative truth.
  function bounds(pred, halfWidth, floor) {
    const lo = pred.map((v, j) => v - halfWidth[j]), hi = pred.map((v, j) => v + halfWidth[j]);
    return {lower: floor === undefined ? lo : lo.map(v => Math.max(floor, v)), upper: hi};
  }

  // Normalized calibration: per bin {offset, quantile} of the scores |r| / (offset + |pred|).
  function calibrateNormalized(truth, pred, coverageLevel) {
    if (!(coverageLevel > 0 && coverageLevel < 1)) throw new Error('coverage must lie in (0, 1)');
    if (!truth.length || truth.length !== pred.length) throw new Error('calibration needs paired predictions');
    const m = truth[0].length, offset = [], quantile = [];
    let capped = false;
    for (let j = 0; j < m; j++) {
      const residuals = truth.map((t, i) => Math.abs(t[j] - pred[i][j]));
      // A floor keeps the scale positive for a bin whose calibration residuals are all zero.
      const o = Math.max(residuals.reduce((a, b) => a + b, 0) / residuals.length, 1e-9);
      const q = conformalQuantile(residuals.map((r, i) => r / (o + Math.abs(pred[i][j]))), coverageLevel);
      offset.push(o);
      quantile.push(q.value);
      capped = capped || q.capped;
    }
    return {coverage: coverageLevel, n: truth.length, scale: 'offset_plus_abs_prediction', offset, quantile, capped};
  }

  // Half-widths of a normalized calibration at one prediction vector.
  function normalizedHalfWidth(cal, pred) { return pred.map((v, j) => cal.quantile[j] * (cal.offset[j] + Math.abs(v))); }

  // Coverage by predicted amplitude: cells are split into `strata` equal-count groups by |pred|
  // (pooled over bins), so a marginal interval that over-covers empty bins and under-covers
  // strong lines shows as a spread between strata. Returns [{upper_abs_prediction, n, coverage}].
  function conditionalCoverage(truth, pred, halfWidth, strata) {
    const widthAt = typeof halfWidth === 'function' ? halfWidth : (i, j) => halfWidth[j];
    const cells = [];
    truth.forEach((t, i) => t.forEach((v, j) => cells.push({a: Math.abs(pred[i][j]), inside: Math.abs(v - pred[i][j]) <= widthAt(i, j)})));
    cells.sort((x, y) => x.a - y.a);
    const k = Math.max(1, strata || 3), out = [];
    for (let s = 0; s < k; s++) {
      const part = cells.slice(Math.floor(s * cells.length / k), Math.floor((s + 1) * cells.length / k));
      if (!part.length) continue;
      out.push({upper_abs_prediction: part[part.length - 1].a, n: part.length,
        coverage: part.filter(c => c.inside).length / part.length});
    }
    return out;
  }

  S.uncertainty = Object.freeze({conformalQuantile, calibrate, coverage, meanWidth, bounds,
    calibrateNormalized, normalizedHalfWidth, conditionalCoverage});
  if (typeof module !== 'undefined' && module.exports) module.exports = S.uncertainty;
})(globalThis);
