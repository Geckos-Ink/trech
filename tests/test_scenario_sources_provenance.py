#!/usr/bin/env python3
"""`trech run` provenance names the JavaScript the run evaluated (`scenario_sources`, 2026-12-16).

Hook code is not part of `config_json`, so two runs can share a `config_hash` and still run
different hooks. A scenario-backed lab already recorded `lab_script`; a plain `trech run` now
records the same identity on `run_start`, `run_end` and `run_failed`: `entry`, every evaluated
source in load order as {path, sha256} with paths relative to the entry's directory, the
`TRECH_READ_JSON` files as `data`, and `sources_sha256` over the (path, sha256) pairs (data after
the sources, prefixed `data:`). `trech-ml harvest` reuses a finished run only while every one of
these files keeps its bytes.

Checks: an included helper and a read data file appear with the SHA-256 of their bytes and the
digest is recomputed from them; run_start and run_end agree; editing only the helper changes the
helper's digest and `sources_sha256` but not `config_hash`; a scenario that throws after its
include records the include in `run_failed`.

Usage: test_scenario_sources_provenance.py <path to trech>
"""

from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

CONFIG = {
    "environment": {"worldSizeMm": 30, "worldMaterial": "G4_WATER"},
    "beam": {"particle": "gamma", "energyMeV": 0.1, "direction": [0, 0, 1]},
    "run": {"nEvents": 2, "seed": 7, "threads": 1},
}


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def records(output: Path) -> list[dict]:
    return [json.loads(line) for line in (output / "trech_provenance.jsonl").read_text().splitlines() if line.strip()]


def run(trech: str, script: Path, output: Path) -> subprocess.CompletedProcess:
    return subprocess.run([trech, "run", str(script), "--output", str(output)],
                          capture_output=True, text=True, timeout=300)


def digest(identity: dict) -> str:
    combined = b""
    for prefix, items in (("", identity["sources"]), ("data:", identity.get("data", []))):
        for item in items:
            combined += (prefix + item["path"]).encode() + b"\0" + item["sha256"].encode() + b"\n"
    return hashlib.sha256(combined).hexdigest()


def main() -> int:
    trech = sys.argv[1]
    failures: list[str] = []

    def check(ok: bool, what: str) -> None:
        if not ok:
            failures.append(what)

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "lib").mkdir()
        helper = root / "lib" / "helper.js"
        helper.write_text("globalThis.HELPER_SEED = 7;\n")
        table = root / "table.json"
        table.write_text('{"events": 2}\n')
        main_js = root / "main.js"
        main_js.write_text('TRECH_INCLUDE("lib/helper.js");\nconst table = TRECH_READ_JSON("table.json");\n'
                           "globalThis.TRECH_CONFIG = " + json.dumps(CONFIG) + ";\n")

        first = run(trech, main_js, root / "out1")
        check(first.returncode == 0, "clean run exits 0: " + first.stderr[-400:])
        out = records(root / "out1")
        phases = [r["phase"] for r in out]
        check(phases == ["run_start", "run_end"], f"phases {phases}")
        identity = out[-1].get("scenario_sources") or {}
        check(identity.get("entry") == str(main_js), f"entry {identity.get('entry')}")
        check([s["path"] for s in identity.get("sources", [])] == ["main.js", "lib/helper.js"],
              f"sources {identity.get('sources')}")
        check({s["path"]: s["sha256"] for s in identity.get("sources", [])} ==
              {"main.js": sha(main_js), "lib/helper.js": sha(helper)}, "per-source SHA-256 of the bytes read")
        check(identity.get("data") == [{"path": "table.json", "sha256": sha(table)}], f"data {identity.get('data')}")
        check(identity.get("sources_sha256") == digest(identity), "sources_sha256 recomputes from the pairs")
        check(out[0].get("scenario_sources") == identity, "run_start and run_end name the same sources")
        check("lab_script" not in out[-1], "a plain run records no lab_script")

        helper.write_text("globalThis.HELPER_SEED = 8;\n")
        second = run(trech, main_js, root / "out2")
        check(second.returncode == 0, "second run exits 0")
        edited = records(root / "out2")[-1]
        check(edited["config_hash"] == out[-1]["config_hash"], "an edited helper leaves config_hash unchanged")
        check(edited["scenario_sources"]["sources"][1]["sha256"] == sha(helper) and
              edited["scenario_sources"]["sources_sha256"] != identity.get("sources_sha256"),
              "an edited helper changes its digest and sources_sha256")

        failing = root / "fails.js"
        failing.write_text('TRECH_INCLUDE("lib/helper.js");\nthrow new Error("after include");\n')
        third = run(trech, failing, root / "out3")
        check(third.returncode == 1, "a throwing scenario exits 1")
        failed = records(root / "out3")
        check([r["phase"] for r in failed] == ["run_failed"], "one run_failed record")
        check([s["path"] for s in failed[0].get("scenario_sources", {}).get("sources", [])] == ["fails.js", "lib/helper.js"],
              f"run_failed names the sources read before the failure: {failed[0].get('scenario_sources')}")

    for failure in failures:
        print("FAIL:", failure)
    if not failures:
        print("scenario_sources provenance: sources, data, digest, edit sensitivity and run_failed pass")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
