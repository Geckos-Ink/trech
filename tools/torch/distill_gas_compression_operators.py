#!/usr/bin/env python3
"""Distil the gas-compression operators from validation-only teachers.

Two engine operators serve ``examples/scenarios/gas_compression_heat``:

``gas_level_relaxation_operator`` (atomic band, ``ctx.react``, role ``internal_level_relaxation``)
    The odds that a molecule ATTEMPTS one jump on one quantized internal ladder (a rotational
    ladder of one nuclear-spin class, or a vibrational normal mode) during one relaxation step,
    from the log of the number of relaxing collisions it undergoes in that step,
    ``ln n = ln(collision rate * step / collision number)``. Teacher::

        hazard = 1 - exp(-n)

    the probability that at least one relaxing collision happens. The model has ONE output and the
    scenario's up/down channels both carry detailed balance (``log_balance``), so the engine routes
    the attempt uniformly between them and accepts each with ``min(1, pi(target) / pi(current))``
    (a Metropolis step). Why the split: a ladder's equilibrium is the product of its rungs' up/down
    ratios, so any learned error in those ratios compounds over the 20-40 rungs a rotational
    ladder populates. A first design that learned the acceptance itself (a SiLU network fitted to
    1e-4 standardized loss) shifted CO2's rotational energy by ~100 %. With one attempt output the
    up and down odds of a rung come from the same evaluation, and detailed balance is exact
    whatever the fit error; the learned part sets only how fast a ladder relaxes.

``gas_conductivity_operator`` (nano band, ``ctx.evolve`` assignment, role ``gas_transport_property``)
    The thermal conductivity of a dilute gas at a face between two gas slabs (or a slab and a
    wall) from the molecule's mass, its collision diameter, the internal heat capacity measured on
    the engine's own level populations and the face temperature. Teacher: Chapman-Enskog
    hard-sphere viscosity with Eucken's internal-energy correction,
    ``lambda = (eta / m) k (15/4 + c_int)``, ``eta = 5/16 sqrt(pi m k T) / (pi sigma^2)``. Fitted in
    log space.

Both teachers are closed-form validation references (``measured: false``); they never run on the
scenario's normal path. Generated run-shaped datasets live under ``build/`` and are not source; the
portable JSON models and manifests under ``data/gas_compression`` are.

    PYTHONPATH=tools/torch python3 tools/torch/distill_gas_compression_operators.py
"""

from __future__ import annotations

import argparse
import json
import math
import random
import shutil
from pathlib import Path
from typing import Callable, Dict, Iterable, List

from trech_torch.train_surrogate import main as train_surrogate

Row = Dict[str, float]

K_B = 1.380649e-23          # J/K
AMU = 1.66053906660e-27     # kg

RELAXATION_INPUTS = ["ln_relaxing_collisions"]
RELAXATION_OUTPUTS = ["hazard"]
CONDUCTIVITY_INPUTS = ["face_temperature_k", "molecular_mass_u", "collision_diameter_angstrom",
                       "internal_heat_capacity_k"]
CONDUCTIVITY_OUTPUTS = ["set_conductivity_w_mk"]

# ln n from a step that barely relaxes a slow vibration (n ~ 1e-7) to one in which a fast rotation
# relaxes millions of times. The attempt saturates at 1 beyond n ~ 30.
LN_COLLISIONS_RANGE = (-16.0, 24.0)
# Faces of the scenario (gas_compression_heat.ui.js: 40-1000 K starts, compression ratio <= 10).
CONDUCTIVITY_RANGES = {
    "face_temperature_k": (30.0, 3000.0),
    "molecular_mass_u": (1.8, 60.0),
    "collision_diameter_angstrom": (2.2, 5.0),
    "internal_heat_capacity_k": (0.0, 6.0),
}


def relaxation_teacher(ln_collisions: float) -> float:
    """At least one relaxing collision in the step (validation-only teacher)."""
    return -math.expm1(-math.exp(ln_collisions))


def conductivity_teacher(row: Row) -> float:
    """Chapman-Enskog hard-sphere viscosity + Eucken correction (validation-only teacher)."""
    m = row["molecular_mass_u"] * AMU
    sigma = row["collision_diameter_angstrom"] * 1e-10
    t = row["face_temperature_k"]
    eta = 5.0 / 16.0 * math.sqrt(math.pi * m * K_B * t) / (math.pi * sigma * sigma)
    return eta / m * K_B * (15.0 / 4.0 + row["internal_heat_capacity_k"])


def relaxation_rows(seed: int, count: int) -> List[Row]:
    rng = random.Random(seed)
    rows: List[Row] = []
    for _ in range(count):
        x = rng.uniform(*LN_COLLISIONS_RANGE)
        rows.append({"ln_relaxing_collisions": x, "hazard": relaxation_teacher(x)})
    return rows


def conductivity_rows(seed: int, count: int) -> List[Row]:
    rng = random.Random(seed)
    rows: List[Row] = []
    for _ in range(count):
        row = {
            # Log-uniform in temperature and mass: 40 K hydrogen to hot compressed argon.
            "face_temperature_k": math.exp(rng.uniform(*map(math.log, CONDUCTIVITY_RANGES["face_temperature_k"]))),
            "molecular_mass_u": math.exp(rng.uniform(*map(math.log, CONDUCTIVITY_RANGES["molecular_mass_u"]))),
            "collision_diameter_angstrom": rng.uniform(*CONDUCTIVITY_RANGES["collision_diameter_angstrom"]),
            "internal_heat_capacity_k": rng.uniform(*CONDUCTIVITY_RANGES["internal_heat_capacity_k"]),
        }
        # A quarter of the faces are monatomic (no internal levels at all): c_int is exactly 0
        # there, the low edge of the measured domain rather than a point beyond it.
        if rng.random() < 0.25:
            row["internal_heat_capacity_k"] = 0.0
        row["set_conductivity_w_mk"] = conductivity_teacher(row)
        rows.append(row)
    return rows


def _write_jsonl(path: Path, records: Iterable[dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as stream:
        for record in records:
            stream.write(json.dumps(record, separators=(",", ":")) + "\n")


def _make_run(path: Path, rows: List[Row], tag: str, characteristic_mm: float, seed: int) -> None:
    """A run-shaped teacher dataset: the characteristic length tags its dimension-scale band."""
    path.mkdir(parents=True, exist_ok=True)
    _write_jsonl(path / "trech_scores.jsonl", [{
        "phase": "run_summary", "n_events": len(rows), "system_volume_mm3": characteristic_mm ** 3,
    }])
    config = {"run": {"nEvents": len(rows), "seed": seed},
              "detector": {"worldSizeMm": characteristic_mm},
              "determinism": {"mode": "strict"}}
    _write_jsonl(path / "trech_provenance.jsonl", [{
        "seed": seed, "n_events": len(rows), "determinism_mode": "strict",
        "config_json": json.dumps(config, separators=(",", ":")),
    }])
    chunk = 512
    _write_jsonl(path / "trech_hook_emits.jsonl", [{
        "phase": "hook_emit", "event_id": begin, "hook": "validation_only_teacher", "tag": tag,
        "payload": {"samples": rows[begin:begin + chunk]},
    } for begin in range(0, len(rows), chunk)])


def _train(name: str, tag: str, inputs: List[str], outputs: List[str], work_root: Path,
           model_root: Path, rows: Callable[[int, int], List[Row]], characteristic_mm: float,
           seed: int, train_rows: int, widths: str, epochs: int, teacher: str, description: str,
           extra: Iterable[str]) -> None:
    shutil.rmtree(work_root / name, ignore_errors=True)
    train_dir = work_root / name / "train"
    holdout_dir = work_root / name / "holdout"
    _make_run(train_dir, rows(seed, train_rows), tag, characteristic_mm, seed)
    _make_run(holdout_dir, rows(seed + 100003, max(4000, train_rows // 4)), tag, characteristic_mm,
              seed + 100003)
    rc = train_surrogate([
        "--runs", str(train_dir), "--validation-runs", str(holdout_dir),
        "--source", "hook_emits", "--tag", tag, "--expand", "samples",
        "--inputs", ",".join(inputs), "--outputs", ",".join(outputs),
        "--out-json", str(model_root / f"{name}.json"),
        "--manifest", str(model_root / f"{name}.manifest.json"),
        "--widths", widths, "--epochs", str(epochs), "--lr", "0.004", "--l2", "0",
        "--lr-final-factor", "0.02", "--seed", str(seed),
        "--teacher", teacher, "--measured", "false", "--note", description, *extra,
    ])
    if rc != 0:
        raise SystemExit(rc)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--work-root", default="build/dev/gas_compression_teachers")
    parser.add_argument("--model-root", default="data/gas_compression")
    parser.add_argument("--epochs", type=int, default=6000)
    parser.add_argument("--rows", type=int, default=40000)
    parser.add_argument("--only", action="append", default=None,
                        help="retrain only the named operator(s) (repeatable); default retrains both")
    args = parser.parse_args()
    work_root = Path(args.work_root).resolve()
    model_root = Path(args.model_root).resolve()
    model_root.mkdir(parents=True, exist_ok=True)
    wanted = set(args.only or ["gas_level_relaxation_operator", "gas_conductivity_operator"])

    if "gas_level_relaxation_operator" in wanted:
        _train(
            "gas_level_relaxation_operator", "gas_level_relaxation_teacher", RELAXATION_INPUTS,
            RELAXATION_OUTPUTS, work_root, model_root, relaxation_rows, 3e-7, 2026121001, args.rows,
            "32,32", max(args.epochs, 20000),
            "validation-only Poisson relaxing-collision attempt 1 - exp(-n)",
            "Atomic-band odds that a molecule attempts one jump on a quantized internal ladder in "
            "one relaxation step, from the log number of relaxing collisions in the step. The "
            "engine routes the attempt uniformly between the up/down channels and accepts each "
            "with the exact Metropolis ratio of the declared levels (ctx.react log_balance), so "
            "detailed balance never depends on this fit; it sets only the relaxation speed. "
            "Targets are a kinetic-theory teacher, not measurements.",
            # Identity output: the attempt saturates at exactly 1 for fast modes (a logit link
            # cannot reach it), and a slow mode's small odds only set how slowly it relaxes.
            [])

    if "gas_conductivity_operator" in wanted:
        _train(
            "gas_conductivity_operator", "gas_conductivity_teacher", CONDUCTIVITY_INPUTS,
            CONDUCTIVITY_OUTPUTS, work_root, model_root, conductivity_rows, 1e-4, 2026121002,
            args.rows, "32,32", args.epochs,
            "validation-only Chapman-Enskog hard-sphere viscosity with Eucken correction",
            "Nano-band thermal conductivity of a dilute gas at a slab face from molecular mass, "
            "collision diameter, the internal heat capacity measured on the engine's level "
            "populations and the face temperature. Distilled from the hard-sphere Chapman-Enskog "
            "viscosity with Eucken's internal-energy correction; not measured conductivities.",
            ["--log-outputs", ",".join(CONDUCTIVITY_OUTPUTS)])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
