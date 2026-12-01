#!/usr/bin/env python3
"""`analytic.stepEnergyBalance` grades the energy balance of every recorded Geant4 step.

For each step, E_pre + Q = E_post + sum T_secondary + deposit, where Q is the rest-mass energy
the step released (sim/EnergyBalance.hpp stepAccount). The run-end scores carry a
`step_energy_balance` block per defining process and two engine law checks:
`energy.step_balance_all` (non-hadronic steps, relative tolerance 1e-12) and
`energy.step_balance_hadronic` (each step at its Geant4 model's own energy-check levels).

Checks, on real strict Geant4 runs in water:
- 20 MeV gamma: every non-hadronic step balances; `conv` and `annihil` release |Q| = 2 m_e c^2;
  electrons slowed to rest are counted in the medium (`stopped_in_medium`); nothing unaccounted;
- the same config without the flag has identical scores apart from the new block and checks;
- 20 MeV neutron: hadronic steps balance at Geant4's levels and the neutron killer's removals
  are reported (`removed_with_kinetic_energy`), not graded;
- two worker threads merge the per-process tallies and both checks pass.

Usage: test_step_energy_balance.py <path to trech>
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

ME2 = 2 * 0.51099891  # CLHEP electron_mass_c2, the value Geant4 uses


def config(particle: str, energy: float, flag: bool, threads: int | None = None) -> dict:
    cfg = {"environment": {"worldSizeMm": 400, "worldMaterial": "G4_WATER"},
           "beam": {"particle": particle, "energyMeV": energy, "direction": [0, 0, 1]},
           "run": {"nEvents": 30, "seed": 3}, "determinism": {"mode": "strict"}}
    if threads:
        cfg["run"]["threads"] = threads
    if flag:
        cfg["analytic"] = {"stepEnergyBalance": True}
    return cfg


def run(trech: str, work: Path, name: str, cfg: dict) -> dict:
    script = work / f"{name}.js"
    script.write_text("globalThis.TRECH_CONFIG = " + json.dumps(cfg) + ";\n")
    out = work / name
    proc = subprocess.run([trech, "run", str(script), "--output", str(out)], capture_output=True,
                          text=True, timeout=600)
    if proc.returncode != 0:
        raise SystemExit(f"{name}: trech exited {proc.returncode}\n{proc.stderr[-2000:]}")
    return json.loads((out / "trech_scores.jsonl").read_text().splitlines()[-1])


def checks(scores: dict) -> dict:
    return {c["law"]: c for c in scores.get("law_checks", []) if c.get("origin") == "engine"}


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    trech = sys.argv[1]
    problems = []

    def expect(ok: bool, message: str) -> None:
        print(("PASS " if ok else "FAIL ") + message)
        if not ok:
            problems.append(message)

    with tempfile.TemporaryDirectory(prefix="trech_step_balance_") as tmp:
        work = Path(tmp)
        gamma = run(trech, work, "gamma", config("gamma", 20.0, True))
        block = gamma.get("step_energy_balance", {})
        procs = block.get("by_process", {})
        law = checks(gamma).get("energy.step_balance_all", {})
        expect(law.get("passed") is True and law.get("samples", 0) == block.get("samples") > 100
               and block.get("unaccounted") == 0,
               f"gamma: {block.get('samples')} steps balance (max relative {law.get('max_abs_error')})")
        expect(all(abs(procs.get(p, {}).get("max_abs_rest_mass_released_mev", 0) - ME2) < 1e-9
                   for p in ("conv", "annihil")),
               "conversion and annihilation release |Q| = 2 m_e c^2")
        expect(procs.get("eIoni", {}).get("stopped_in_medium", 0) > 0,
               "electrons slowed to rest stay in the medium")
        plain = run(trech, work, "gamma_plain", config("gamma", 20.0, False))
        stripped = {k: v for k, v in gamma.items() if k not in ("step_energy_balance", "law_checks", "config_hash")}
        expect(stripped == {k: v for k, v in plain.items() if k not in ("law_checks", "config_hash")}
               and "step_energy_balance" not in plain,
               "observation only: scores without the flag are identical apart from the new block")

        neutron = run(trech, work, "neutron", config("neutron", 20.0, True))
        nprocs = neutron["step_energy_balance"]["by_process"]
        hadronic = checks(neutron).get("energy.step_balance_hadronic", {})
        expect(hadronic.get("passed") is True and nprocs.get("hadElastic", {}).get("class") == "hadronic"
               and nprocs.get("neutronInelastic", {}).get("samples", 0) > 0,
               f"neutron: {hadronic.get('samples')} hadronic steps within Geant4's levels "
               f"(max |dE| {hadronic.get('max_abs_error')} MeV)")
        expect(checks(neutron).get("energy.step_balance_all", {}).get("passed") is True,
               "neutron: every non-hadronic step balances")
        expect(nprocs.get("nKiller", {}).get("unaccounted", {}).get("removed_with_kinetic_energy", 0) > 0
               and nprocs["nKiller"]["samples"] == 0,
               "the neutron killer's removals are reported, not graded")

        mt = run(trech, work, "neutron_mt", config("neutron", 20.0, True, threads=2))
        mt_checks = checks(mt)
        expect(mt["step_energy_balance"]["samples"] > 100
               and all(mt_checks.get(l, {}).get("passed") for l in
                       ("energy.step_balance_all", "energy.step_balance_hadronic")),
               "two worker threads merge the tallies and both checks pass")
    print(f"{'FAILED' if problems else 'ok'}: step energy balance")
    return 1 if problems else 0


if __name__ == "__main__":
    raise SystemExit(main())
