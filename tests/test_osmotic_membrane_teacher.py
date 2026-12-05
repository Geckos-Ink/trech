#!/usr/bin/env python3
"""Harvested membrane updates agree with the teacher and leave the run unchanged.

Covers the three membrane/particle combinations: operator particles with the membrane operator (the
default since 2026-12-05: the authored law labels the operator's states without being applied),
operator particles with the retired authored membrane (`membrane_source=reference`), and the strict
reference path. Also checks that the validation-only shadow teacher membrane changes nothing but the
`membrane_shadow` summary block.
"""
from __future__ import annotations

import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCENARIO = ROOT / "examples/scenarios/testscenario_osmotic/testscenario_osmotic.js"
TAG = "osmotic_membrane_teacher"


def run(binary: Path, output: Path, **params: object) -> list[str]:
    overrides = [arg for key, value in params.items() for arg in ("--param", f"{key}={json.dumps(value)}")]
    result = subprocess.run([binary, "run", SCENARIO, "--events", "42", "--strict-config",
                             *overrides, "--output", output], cwd=ROOT, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stderr)
    summary = json.loads((output / "trech_scores.jsonl").read_text().splitlines()[-1])
    assert summary.get("hook_emit_dropped_count", 0) == 0
    return (output / "trech_hook_emits.jsonl").read_text().splitlines()


def verify_samples(samples: list[dict], particle_source: str, membrane_source: str) -> None:
    assert [sample["tick"] for sample in samples] == [1, 21, 41]
    assert samples[1]["pressure_inside"] != samples[1]["pressure_outside"]
    for sample in samples:
        assert sample["schema"] == "trech_osmotic_membrane_teacher_v2"
        assert sample["reference_kind"] == "teacher" and sample["particle_source"] == particle_source
        assert sample["membrane_source"] == membrane_source
        rows = sample["rows"]
        assert 160 <= len(rows) <= 168 and {r["substep"] for r in rows} == set(range(6))
        assert len({(r["substep"], r["vertex"]) for r in rows}) == len(rows)
        for row in rows:
            assert 0 <= row["vertex"] < 642
            pressure = sample["pressure_mobility"] * (sample["pressure_inside"] - sample["pressure_outside"])
            area = 2 * sample["area_stiffness"] * (row["membrane_area"] / sample["membrane_area0"] - 1) / sample["membrane_area0"]
            rate = -sample["membrane_mobility"] * (-pressure / sample["membrane_mobility"] * row["dvolume_drho"]
                                          + area * row["darea_drho"] + 2 * sample["bend_stiffness"] * row["bend"])
            assert math.isclose(row["d_rho_dt"], rate, rel_tol=1e-14, abs_tol=1e-16), row
            updated = row["rho"] + sample["dt"] * row["d_rho_dt"]
            clamped = min(sample["rho_max"], max(sample["rho_min"], updated))
            assert math.isclose(row["rho_after"], clamped, rel_tol=0, abs_tol=3e-16), row


def main() -> None:
    binary = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="trech_osmotic_teacher_") as tmp:
        root = Path(tmp)
        baseline = run(binary, root / "baseline")
        harvest = run(binary, root / "harvest", harvest_membrane_teacher=True)
        assert harvest == run(binary, root / "repeat", harvest_membrane_teacher=True)
        records = [json.loads(line) for line in harvest]
        assert [line for line, rec in zip(harvest, records) if rec["tag"] != TAG] == baseline
        verify_samples([rec["payload"] for rec in records if rec["tag"] == TAG], "operator", "operator")
        provenance = [json.loads(line) for line in (root / "harvest" / "trech_provenance.jsonl").read_text().splitlines()]
        config = json.loads(provenance[-1]["config_json"])
        assert config["hooks"]["inputs"]["harvest_membrane_teacher"] is True
        authored = run(binary, root / "authored", membrane_source="reference")
        authored_harvest = run(binary, root / "authored_harvest", membrane_source="reference",
                               harvest_membrane_teacher=True)
        assert [line for line in authored_harvest if json.loads(line)["tag"] != TAG] == authored
        verify_samples([rec["payload"] for rec in map(json.loads, authored_harvest) if rec["tag"] == TAG],
                       "operator", "reference")
        reference = run(binary, root / "reference", physics_source="reference", harvest_membrane_teacher=True)
        verify_samples([rec["payload"] for rec in map(json.loads, reference) if rec["tag"] == TAG],
                       "reference", "reference")
        check_shadow(baseline, run(binary, root / "shadow", shadow_membrane_teacher=True))


def check_shadow(baseline: list[str], shadow: list[str]) -> None:
    """The shadow teacher membrane observes only: every emit but the summary's new block is equal."""
    assert len(shadow) == len(baseline)
    for plain, observed in zip(baseline, shadow):
        plain_rec, observed_rec = json.loads(plain), json.loads(observed)
        if plain_rec["tag"] != "final_summary":
            assert plain == observed
            continue
        block = observed_rec["payload"].pop("membrane_shadow")
        assert observed_rec == plain_rec
        assert block["schema"] == "trech_osmotic_membrane_shadow_v1" and block["ticks"] == 42
        assert 0.0 <= block["vertex_rms_radius_gap_mean"] <= block["vertex_rms_radius_gap_max"] < 0.5
        assert block["volume_fraction_gap_max"] < 0.01


if __name__ == "__main__":
    main()
