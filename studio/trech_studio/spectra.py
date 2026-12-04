"""Spectrum-prediction workspace model, built from a run's hook emits (pure: no Qt, no numpy).

The `spectrum_prediction` scenario emits one ``spectrum_prediction`` record per target, a
``spectrum_summary`` and, in Studio mode, a ``spectrum_model_report`` leaderboard plus an
optional ``spectrum_geant4_context``. Studio shows exactly those engine-emitted numbers: it never
evaluates a model, recomputes a metric or fills a missing prediction. A null prediction (strict
mode, missing atomic stage) stays null and is reported in words.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import math
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple

INPUT_SCHEMA = "trech_spectrum_inputs_v1"
EXTENSION = "spectrum_prediction"
TAGS = ("spectrum_prediction", "spectrum_summary", "spectrum_model_report", "spectrum_geant4_context")


def _finite_list(values: Any, length: int, name: str) -> Optional[Tuple[float, ...]]:
    if values is None:
        return None
    if not isinstance(values, list) or len(values) != length:
        raise ValueError(f"{name} must list {length} values")
    out = tuple(float(v) for v in values)
    if not all(math.isfinite(v) for v in out):
        raise ValueError(f"{name} contains non-finite values")
    return out


@dataclass(frozen=True)
class StageTrust:
    model: str
    element: Optional[str]
    in_domain: Optional[bool]
    out_of_domain_inputs: Tuple[str, ...]
    starved_inputs: Tuple[str, ...]
    joint_starved: Optional[bool]
    joint_measured: Optional[bool]
    holdout_r2: Optional[float]
    holdout_samples: Optional[int]

    @property
    def badges(self) -> Tuple[str, ...]:
        """Engine-set flags only; an unchecked joint test is stated, never shown as clean."""
        out: List[str] = []
        if self.in_domain is False:
            out.append("EXTRAPOLATING")
        if self.starved_inputs:
            out.append("STARVED REGION")
        if self.joint_measured is False:
            out.append("JOINT NOT CHECKED")
        elif self.joint_starved:
            out.append("STARVED REGION (JOINT)")
        if self.holdout_r2 is None:
            out.append("NO MEASURED ACCURACY")
        return tuple(out)


@dataclass(frozen=True)
class SpectrumInterval:
    """Engine-reported calibrated per-bin interval (nominal marginal coverage, not simultaneous)."""
    lower: Tuple[float, ...]
    upper: Tuple[float, ...]
    nominal_coverage: float
    covered_fraction: Optional[float]
    # "normalized": the engine's input-conditional width quantile * (offset + |prediction|);
    # "marginal": a constant width per bin (models without a normalized block).
    method: str = "marginal"

    def describe(self) -> str:
        covered = "" if self.covered_fraction is None else f"; measured inside {self.covered_fraction:.0%} of bins"
        if self.method == "normalized":
            return (f"{self.nominal_coverage:.0%} per-bin calibrated interval, width scaled by the predicted "
                    f"intensity (normalized split-conformal CV residuals){covered}")
        return f"{self.nominal_coverage:.0%} per-bin calibrated interval (split-conformal CV residuals){covered}"


def _interval(payload: Dict[str, Any], length: int) -> Optional[SpectrumInterval]:
    raw = payload.get("interval")
    if not isinstance(raw, dict):
        return None
    lower = _finite_list(raw.get("lower"), length, "interval.lower")
    upper = _finite_list(raw.get("upper"), length, "interval.upper")
    coverage = raw.get("nominal_coverage")
    if lower is None or upper is None or not isinstance(coverage, (int, float)) or not 0 < coverage < 1:
        raise ValueError("spectrum_prediction interval needs lower/upper vectors and a nominal coverage in (0, 1)")
    if any(lo > hi for lo, hi in zip(lower, upper)):
        raise ValueError("spectrum_prediction interval has lower > upper")
    covered = payload.get("interval_covered_fraction")
    method = raw.get("method", "marginal")
    if method not in ("marginal", "normalized"):
        raise ValueError(f"spectrum_prediction interval has unknown method {method!r}")
    return SpectrumInterval(lower=lower, upper=upper, nominal_coverage=float(coverage),
                            covered_fraction=float(covered) if isinstance(covered, (int, float)) else None,
                            method=method)


@dataclass(frozen=True)
class SpectrumRecord:
    kind: str
    id: str
    label: str
    split: str
    unit: str
    centers: Tuple[float, ...]
    measured: Tuple[float, ...]
    predicted: Optional[Tuple[float, ...]]
    inference: str
    metrics: Optional[Dict[str, Any]]
    stages: Tuple[StageTrust, ...]
    measured_bands: Tuple[Dict[str, Any], ...]
    sources: Dict[str, Any]
    display: Dict[str, Any]
    honesty: str
    interval: Optional[SpectrumInterval] = None
    payload: Dict[str, Any] = field(repr=False, compare=False, default_factory=dict)

    @property
    def held_out(self) -> bool:
        return self.split == "test"

    def summary_line(self) -> str:
        m = self.metrics or {}
        split = {"test": "held-out", "train": "training member"}.get(self.split, self.split)
        if self.predicted is None:
            return f"{self.label} · {split} · no prediction ({self.inference})"
        return f"{self.label} · {split} · RMSE {m.get('rmse', float('nan')):.3f} · cos {m.get('cosine', float('nan')):.3f}"


def geant4_input_lines(payload: Dict[str, Any]) -> List[str]:
    """Describe the live Geant4 atomic inputs a record's atomic rung read, as emitted.

    Atom records carry one check (``geant4_atomic_inputs``), molecule records one per pooled
    element. Absent when the exported atomic model takes no Geant4 inputs.
    """
    inputs = payload.get("geant4_atomic_inputs")
    if not inputs:
        return []
    checks = {payload.get("label", "atom").split(" ")[0]: inputs} if "source" in inputs else inputs
    lines = []
    for element, check in checks.items():
        if not check:
            continue
        diff = check.get("max_rel_diff_vs_training_catalog")
        lines.append(f"{element}: I = {check.get('mean_excitation_energy_ev', float('nan')):.1f} eV, "
                     f"{len(check.get('photoabs_barn') or ())} photo-absorption cross sections "
                     f"({check.get('source', 'live Geant4 probe')})"
                     + ("" if diff is None else f"; max relative difference from the training catalogue {diff:.1e}"))
    return lines


@dataclass(frozen=True)
class SplitNoise:
    """Trainer-reported atomic split-noise checks; shown, never used for ranking or recomputed."""
    repeats: Optional[int]
    folds: Optional[int]
    repeated_rmse: Optional[float]
    repeated_rmse_std: Optional[float]
    repeated_pooled_r2: Optional[float]
    group_count: Optional[int]
    group_rmse: Optional[float]
    group_rmse_std: Optional[float]
    group_pooled_r2: Optional[float]
    per_group: Tuple[Tuple[str, int, float], ...]

    @property
    def worst_group(self) -> Optional[Tuple[str, int, float]]:
        return max(self.per_group, key=lambda g: g[2]) if self.per_group else None

    def repeated_text(self) -> str:
        if self.repeated_rmse is None:
            return "—"
        std = "" if self.repeated_rmse_std is None else f" ± {self.repeated_rmse_std:.3f}"
        return f"{self.repeated_rmse:.3f}{std}"

    def group_text(self) -> str:
        if self.group_rmse is None:
            return "—"
        worst = self.worst_group
        tail = f" (worst {worst[0]} {worst[2]:.3f})" if worst else ""
        return f"{self.group_rmse:.3f}{tail}"

    def describe(self) -> str:
        parts = []
        if self.repeated_rmse is not None:
            r2 = "" if self.repeated_pooled_r2 is None else f", pooled R² {self.repeated_pooled_r2:.3f}"
            parts.append(f"{self.repeats}× repeated {self.folds}-fold CV RMSE {self.repeated_text()}{r2}")
        if self.group_rmse is not None:
            r2 = "" if self.group_pooled_r2 is None else f", pooled R² {self.group_pooled_r2:.3f}"
            parts.append(f"leave-one-group-out over {self.group_count} groups RMSE {self.group_rmse:.3f}{r2}")
            parts.extend(f"  {name} (n={n}): RMSE {rmse:.3f}" for name, n, rmse in self.per_group)
        return "\n".join(parts)


def _finite(value: Any) -> Optional[float]:
    return float(value) if isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value) else None


def _split_noise(raw: Any) -> Optional[SplitNoise]:
    if not isinstance(raw, dict):
        return None
    rc = raw.get("repeated_cv") if isinstance(raw.get("repeated_cv"), dict) else {}
    gc = raw.get("group_cv") if isinstance(raw.get("group_cv"), dict) else {}
    if not rc and not gc:
        return None
    per_group = []
    for g in gc.get("per_group") or ():
        rmse = _finite(g.get("rmse")) if isinstance(g, dict) else None
        if rmse is None or not isinstance(g.get("n"), int):
            raise ValueError("spectrum_model_report group_cv.per_group needs a group, integer n and finite rmse")
        per_group.append((str(g.get("group")), int(g["n"]), rmse))
    return SplitNoise(repeats=rc.get("repeats"), folds=rc.get("folds"),
                      repeated_rmse=_stat(rc.get("per_fold_rmse")), repeated_rmse_std=_stat(rc.get("per_fold_rmse"), "std"),
                      repeated_pooled_r2=_stat(rc.get("pooled_r2")),
                      group_count=gc.get("groups"), group_rmse=_stat(gc.get("rmse")),
                      group_rmse_std=_stat(gc.get("rmse"), "std"), group_pooled_r2=_finite(gc.get("pooled_r2")),
                      per_group=tuple(per_group))


@dataclass(frozen=True)
class LeaderboardRow:
    name: str
    task: str
    family: str
    cv_rmse: Optional[float]
    cv_rmse_std: Optional[float]
    family_cv_rmse: Optional[float]
    test_rmse: Optional[float]
    test_r2: Optional[float]
    test_cosine: Optional[float]
    test_peak_error_nm: Optional[float]
    exported: Optional[str]
    note: str
    split_noise: Optional["SplitNoise"] = None


@dataclass(frozen=True)
class SpectrumWorkspace:
    records: Tuple[SpectrumRecord, ...]
    summary: Optional[Dict[str, Any]]
    leaderboard: Tuple[LeaderboardRow, ...]
    ablation: Tuple[Dict[str, Any], ...]
    report: Optional[Dict[str, Any]]
    geant4_context: Optional[Dict[str, Any]]

    @property
    def is_empty(self) -> bool:
        return not self.records

    def header(self) -> str:
        if self.is_empty:
            return "No spectrum_prediction records in this run."
        held = sum(1 for r in self.records if r.held_out)
        predicted = sum(1 for r in self.records if r.predicted is not None)
        honesty = self.records[0].honesty
        return (f"{len(self.records)} target(s), {predicted} predicted, {held} held-out. {honesty}")


def _stat(block: Any, key: str = "mean") -> Optional[float]:
    if isinstance(block, dict):
        value = block.get(key)
        return float(value) if isinstance(value, (int, float)) else None
    return float(block) if isinstance(block, (int, float)) else None


def _stage(raw: Dict[str, Any]) -> StageTrust:
    r2 = raw.get("holdoutR2")
    return StageTrust(model=str(raw.get("model", "")), element=raw.get("element"),
                      in_domain=raw.get("inDomain"), out_of_domain_inputs=tuple(raw.get("outOfDomainInputs") or ()),
                      starved_inputs=tuple(raw.get("starvedInputs") or ()), joint_starved=raw.get("jointStarved"),
                      joint_measured=raw.get("jointMeasured"),
                      holdout_r2=float(r2) if isinstance(r2, (int, float)) else None,
                      holdout_samples=raw.get("holdoutSamples"))


def record_from_payload(payload: Dict[str, Any]) -> SpectrumRecord:
    grid = payload.get("grid") or {}
    centers = tuple(float(c) for c in grid.get("centers") or ())
    if not centers:
        raise ValueError("spectrum_prediction record has no grid centers")
    measured = _finite_list(payload.get("measured"), len(centers), "measured")
    predicted = _finite_list(payload.get("predicted"), len(centers), "predicted")
    honesty = (payload.get("honesty") or {}).get("statement") or "Learned prediction; not a Geant4 result."
    return SpectrumRecord(kind=str(payload.get("kind")), id=str(payload.get("id")), label=str(payload.get("label")),
                          split=str(payload.get("split", "unknown")), unit=str(grid.get("unit", "nm")),
                          centers=centers, measured=measured, predicted=predicted,
                          inference=str(payload.get("inference", "unknown")), metrics=payload.get("metrics"),
                          stages=tuple(_stage(s) for s in payload.get("stages") or ()),
                          measured_bands=tuple(payload.get("measured_bands") or ()),
                          sources=dict(payload.get("sources") or {}), display=dict(payload.get("display") or {}),
                          honesty=honesty, interval=_interval(payload, len(centers)) if predicted else None,
                          payload=payload)


def _leaderboard(report: Dict[str, Any]) -> Tuple[LeaderboardRow, ...]:
    rows = []
    order = {name: i for task in ("atomic", "molecular") for i, name in enumerate((report.get("ranking") or {}).get(task, []))}
    for a in report.get("architectures") or ():
        test = a.get("test") or {}
        rows.append(LeaderboardRow(name=a["name"], task=a["task"], family=a["family"],
                                   cv_rmse=_stat(a.get("cv_rmse")), cv_rmse_std=_stat(a.get("cv_rmse"), "std"),
                                   family_cv_rmse=_stat(a.get("family_cv_rmse")), test_rmse=_stat(test.get("rmse")),
                                   test_r2=_stat(test.get("r2")), test_cosine=_stat(test.get("cosine")),
                                   test_peak_error_nm=_stat(test.get("peak_error_nm")), exported=a.get("exported"),
                                   note=str(a.get("note", "")), split_noise=_split_noise(a.get("split_noise"))))
    rows.sort(key=lambda r: (r.task, order.get(r.name, 1 << 30), r.name))
    return tuple(rows)


def build_spectrum_workspace(emits: Iterable[Any]) -> SpectrumWorkspace:
    """Collect spectrum records from duck-typed emits exposing ``.tag``/``.payload``."""
    records: List[SpectrumRecord] = []
    summary = report = context = None
    for emit in emits:
        tag, payload = getattr(emit, "tag", None), getattr(emit, "payload", None)
        if tag not in TAGS or not isinstance(payload, dict):
            continue
        if tag == "spectrum_prediction":
            records.append(record_from_payload(payload))
        elif tag == "spectrum_summary":
            summary = payload
        elif tag == "spectrum_model_report":
            report = payload
        else:
            context = payload
    return SpectrumWorkspace(records=tuple(records), summary=summary,
                             leaderboard=_leaderboard(report) if report else (),
                             ablation=tuple((report or {}).get("ablation") or ()), report=report,
                             geant4_context=context)


def is_spectrum_mode(config: Dict[str, Any], studio: Dict[str, Any]) -> bool:
    """The Studio extension is active when the scenario declares it (its studio_mode switch)."""
    inputs = (config.get("hooks") or {}).get("inputs") or {}
    return inputs.get("schema") == INPUT_SCHEMA or EXTENSION in (studio.get("extensions") or ())


def plot_bounds(record: SpectrumRecord) -> Tuple[float, float, float, float]:
    """Axis extents for display: data range plus a small margin (a rendering choice)."""
    values = list(record.measured) + list(record.predicted or ()) + list(record.interval.upper if record.interval else ())
    top = max(values) if values else 1.0
    return record.centers[0], record.centers[-1], 0.0, max(top * 1.08, 1e-6)


def format_stage(stage: StageTrust) -> str:
    where = f"{stage.model}" + (f" [{stage.element}]" if stage.element else "")
    r2 = "held-out R² unmeasured" if stage.holdout_r2 is None else f"held-out worst-bin R² {stage.holdout_r2:.2f} (n={stage.holdout_samples})"
    badges = ", ".join(stage.badges) or "in trained domain"
    extra = f"; out-of-domain inputs: {', '.join(stage.out_of_domain_inputs)}" if stage.out_of_domain_inputs else ""
    return f"{where}: {badges}; {r2}{extra}"


def records_for(workspace: SpectrumWorkspace, kind: Optional[str] = None) -> Sequence[SpectrumRecord]:
    return [r for r in workspace.records if kind is None or r.kind == kind]


@dataclass(frozen=True)
class LeaderboardDelta:
    """One architecture in two runs' leaderboards (``base`` → ``other``)."""
    task: str
    name: str
    base_rank: Optional[int]
    other_rank: Optional[int]
    base_cv: Optional[float]
    other_cv: Optional[float]
    base_test: Optional[float]
    other_test: Optional[float]
    verdict: str  # "better", "worse", "within CV noise", "same", "only in base", "only in other", "no CV RMSE"

    @property
    def cv_delta(self) -> Optional[float]:
        if self.base_cv is None or self.other_cv is None:
            return None
        return self.other_cv - self.base_cv


def compare_leaderboards(base: Sequence[LeaderboardRow], other: Sequence[LeaderboardRow]) -> List[LeaderboardDelta]:
    """Pair two runs' architecture rows by (task, architecture name) and compare their CV RMSE.

    Lower RMSE is better. A change no larger than the larger of the two CV standard deviations is
    reported as "within CV noise", not as a gain or a loss: the trainer's CV spread bounds what one
    run can tell apart. Ranks are each run's order within its task. An architecture in only one run
    stays one-sided; nothing is filled in. Rows keep the base's order, then the other run's new ones.
    """
    def ranks(rows: Sequence[LeaderboardRow]) -> Dict[Tuple[str, str], int]:
        seen: Dict[str, int] = {}
        out: Dict[Tuple[str, str], int] = {}
        for row in rows:
            seen[row.task] = seen.get(row.task, 0) + 1
            out[(row.task, row.name)] = seen[row.task]
        return out

    base_by = {(r.task, r.name): r for r in base}
    other_by = {(r.task, r.name): r for r in other}
    base_rank, other_rank = ranks(base), ranks(other)
    keys = [(r.task, r.name) for r in base] + [(r.task, r.name) for r in other if (r.task, r.name) not in base_by]
    out: List[LeaderboardDelta] = []
    for key in keys:
        a, b = base_by.get(key), other_by.get(key)
        if a is None or b is None:
            verdict = "only in other" if a is None else "only in base"
        elif a.cv_rmse is None or b.cv_rmse is None:
            verdict = "no CV RMSE"
        else:
            delta = b.cv_rmse - a.cv_rmse
            noise = max(a.cv_rmse_std or 0.0, b.cv_rmse_std or 0.0)
            if delta == 0.0:
                verdict = "same"
            elif abs(delta) <= noise:
                verdict = "within CV noise"
            else:
                verdict = "better" if delta < 0 else "worse"
        out.append(LeaderboardDelta(
            task=key[0], name=key[1], base_rank=base_rank.get(key), other_rank=other_rank.get(key),
            base_cv=a.cv_rmse if a else None, other_cv=b.cv_rmse if b else None,
            base_test=a.test_rmse if a else None, other_test=b.test_rmse if b else None, verdict=verdict))
    return out
