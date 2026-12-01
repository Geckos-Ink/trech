#!/usr/bin/env python3
"""Run provenance names the PubChem cache records a script read (`pubchem_inputs`).

`TRECH_PUBCHEM(name)` reads a cached compound record. Each run_start, run_end, run_failed and
geometry_refused provenance record of a script that read one carries a
`trech_pubchem_input_snapshot_v1` block: per name {file, bytes, sha256} and the snapshot digest,
the same shape and digest the validation suite's `pubchem_inputs.snapshot` writes for a cache.

Checks, on real `trech run` invocations against a temporary cache:
- the block equals `snapshot()` of the cache for the names read, and `run_errors` accepts it
  against a snapshot of the whole cache;
- a read made in a hook (onRunEnd) appears in run_end but not in run_start;
- a script that throws after a read records the read in run_failed;
- a run that reads nothing has no `pubchem_inputs` key;
- after a record changes on disk, `run_errors` reports the earlier run against the new snapshot.

Usage: test_pubchem_provenance.py <path to trech>
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "validation"))
from trech_validation.pubchem_inputs import run_errors, snapshot  # noqa: E402

BASE = {"environment": {"worldSizeMm": 100, "worldMaterial": "G4_WATER"},
        "beam": {"particle": "gamma", "energyMeV": 0.5}, "run": {"nEvents": 2, "seed": 5},
        "determinism": {"mode": "strict"}}


def record(cid: int, formula: str) -> str:
    return json.dumps({"cid": cid, "molecular_formula": formula, "molecular_weight": 18.0,
                       "density_g_cm3": 1.0})


def provenance(out: Path) -> list:
    path = out / "trech_provenance.jsonl"
    return [json.loads(l) for l in path.read_text().splitlines() if l.strip()] if path.exists() else []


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

    with tempfile.TemporaryDirectory(prefix="trech_pubchem_prov_") as tmp:
        work = Path(tmp)
        cache = work / "cache"
        cache.mkdir()
        (cache / "water.json").write_text(record(962, "H2O"))
        (cache / "hydrogen-peroxide.json").write_text(record(784, "H2O2"))
        env = dict(os.environ, TRECH_PUBCHEM_CACHE_DIR=str(cache))

        def run(name: str, body: str):
            script = work / f"{name}.js"
            script.write_text(body)
            out = work / name
            proc = subprocess.run([trech, "run", str(script), "--output", str(out)], env=env,
                                  capture_output=True, text=True, timeout=300)
            return proc, provenance(out)

        cfg = dict(BASE, hooks={"registered": ["onRunEnd"]})
        proc, records = run("reads", f"""
const water = TRECH_PUBCHEM("water");
globalThis.TRECH_CONFIG = {json.dumps(cfg)};
globalThis.TRECH_HOOKS = {{ onRunEnd(ctx) {{ TRECH_PUBCHEM("hydrogen peroxide"); }} }};
""")
        start = next((r for r in records if r.get("phase") == "run_start"), {})
        end = next((r for r in records if r.get("phase") == "run_end"), {})
        expect(proc.returncode == 0 and start.get("pubchem_inputs") == snapshot(cache, ["water"]),
               "run_start records the script's read with the suite snapshot's shape and digest")
        expect(end.get("pubchem_inputs") == snapshot(cache, ["water", "hydrogen peroxide"]),
               "run_end adds the read the onRunEnd hook made")
        pinned = snapshot(cache, ["water", "hydrogen peroxide"])
        expect(run_errors(work / "reads", pinned) == [], "run_errors accepts the run against a cache snapshot")

        proc, records = run("failed", f"""
TRECH_PUBCHEM("water");
throw new Error("scenario broke after reading");
""")
        failed = records[-1] if records else {}
        expect(proc.returncode != 0 and failed.get("phase") == "run_failed"
               and failed.get("pubchem_inputs") == snapshot(cache, ["water"]),
               "run_failed records the read made before the failure")

        proc, records = run("none", f"globalThis.TRECH_CONFIG = {json.dumps(BASE)};\n")
        expect(proc.returncode == 0 and records and all("pubchem_inputs" not in r for r in records),
               "a run that reads nothing has no pubchem_inputs key")

        (cache / "water.json").write_text(record(962, "H2O") + "\n")
        errors = run_errors(work / "reads", snapshot(cache, ["water", "hydrogen peroxide"]))
        expect(len(errors) == 1 and "'water'" in errors[0],
               f"a changed record is reported against the new snapshot ({errors})")
    print(f"{'FAILED' if problems else 'ok'}: pubchem provenance")
    return 1 if problems else 0


if __name__ == "__main__":
    raise SystemExit(main())
