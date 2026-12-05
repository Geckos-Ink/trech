#!/usr/bin/env python3
"""Audit scenario configs against the TRECH_FLOW validation presets.

Each scenario is wrapped (in a temporary directory, never next to the source)
by a tiny JS entry that includes it, builds its config exactly as `trech
inspect` would, and runs `TRECH_FLOW.check(config, presets)`. Any issue makes
`trech inspect` fail with an `AUDIT` message, which this script reports.

The presets only read the config; they never change what a scenario runs.
They catch authoring defects the engine tolerates silently, for example a
material name that is neither a G4_* NIST material nor declared in
`materials[]` (the detector would substitute a fallback medium).

The `keys` check (included in `all`) needs no JS preset: it reports every
`config_unknown_keys` entry `trech inspect` returns, i.e. config keys the
engine's parser never reads (a misspelling such as `beam.positionMm` for
`originMm`).

Scenarios that read compounds through `TRECH_PUBCHEM` (`beaker_water_n_pentane`, its Studio
variant, `testscenario_h2o_electrolysis_combustion`) need a PubChem cache. The audit uses
`--pubchem-cache`, else `TRECH_PUBCHEM_CACHE_DIR`, else the first existing cache the validation
suite writes (`build/dev/pubchem_cache`, `build/rel/pubchem_cache`, `build/pubchem_cache`), and
reports which one it used. A scenario whose compound is missing from it is reported as not
audited, with the cache miss as its error.

    python3 scripts/audit_flow_presets.py --all
    python3 scripts/audit_flow_presets.py optics_surrogate_demo --presets materials
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCENARIOS = ROOT / "examples" / "scenarios"

WRAPPER = """TRECH_INCLUDE({entry});
(function() {{
  const presets = {presets};
  const original = globalThis.TRECH_CONFIG;
  globalThis.TRECH_CONFIG = function() {{
    const built = typeof original === "function" ? original.apply(this, arguments) : original;
    const config = built && typeof built.build === "function" ? built.build() : built;
    const issues = TRECH_FLOW.check(config, presets);
    if (issues.length) {{
      throw new Error("AUDIT " + JSON.stringify(issues));
    }}
    return built;
  }};
}})();
"""


def find_trech(explicit: str | None) -> Path:
    for candidate in (explicit, os.environ.get("TRECH_BIN")):
        if candidate and Path(candidate).is_file() and os.access(candidate, os.X_OK):
            return Path(candidate)
    # Presets live in the binary's JS bootstrap: prefer the most recent build.
    builds = [p for p in (ROOT / "build/rel/trech", ROOT / "build/dev/trech")
              if p.is_file() and os.access(p, os.X_OK)]
    if builds:
        return max(builds, key=lambda p: p.stat().st_mtime)
    raise SystemExit("trech binary not found (pass --trech or set TRECH_BIN)")


# Build-local caches run_validation_suite.sh fills (PUBCHEM_CACHE defaults to $RUNS_DIR/pubchem_cache).
SUITE_PUBCHEM_CACHES = ("build/dev/pubchem_cache", "build/rel/pubchem_cache", "build/pubchem_cache")


def find_pubchem_cache(explicit: str | None) -> Path | None:
    """The PubChem cache directory the audit hands to `trech inspect` (None: the engine's defaults)."""
    if explicit:
        path = Path(explicit)
        if not path.is_dir():
            raise SystemExit(f"PubChem cache not found: {explicit}")
        return path.resolve()
    env = os.environ.get("TRECH_PUBCHEM_CACHE_DIR")
    if env:
        return Path(env).resolve()
    for relative in SUITE_PUBCHEM_CACHES:
        path = ROOT / relative
        if path.is_dir() and any(path.glob("*.json")):
            return path
    return None


def scenario_entry(name_or_path: str) -> Path:
    path = Path(name_or_path)
    if path.suffix == ".js" and path.is_file():
        return path.resolve()
    entry = SCENARIOS / name_or_path / f"{name_or_path}.js"
    if not entry.is_file():
        raise SystemExit(f"scenario not found: {name_or_path}")
    return entry


def all_entries() -> list[Path]:
    return sorted(d / f"{d.name}.js" for d in SCENARIOS.iterdir()
                  if d.is_dir() and (d / f"{d.name}.js").is_file())


KEYS_CHECK = "keys"


def unknown_key_issues(stdout: str) -> list[str]:
    """Issues for the engine's config_unknown_keys in `trech inspect` output."""
    for line in reversed(stdout.splitlines()):
        line = line.strip()
        if not line.startswith("{"):
            continue
        try:
            inspection = json.loads(line)
        except json.JSONDecodeError:
            continue
        keys = inspection.get("config_unknown_keys") or []
        return [f"{key}: unknown config key (the engine never reads it)" for key in keys]
    return []


def audit(trech: Path, entry: Path, presets: str | list[str], timeout: float,
          pubchem_cache: Path | None = None) -> dict:
    """Return {"scenario", "status": pass|issues|error, "issues", "error"}."""
    env = dict(os.environ)
    if pubchem_cache is not None:
        env["TRECH_PUBCHEM_CACHE_DIR"] = str(pubchem_cache)
    check_keys = presets == "all" or KEYS_CHECK in presets
    js_presets = presets if presets == "all" else [p for p in presets if p != KEYS_CHECK]
    with tempfile.TemporaryDirectory(prefix="trech_flow_audit_") as tmp:
        wrapper = Path(tmp) / "audit.js"
        wrapper.write_text(WRAPPER.format(entry=json.dumps(str(entry)),
                                          presets=json.dumps(js_presets)))
        try:
            proc = subprocess.run([str(trech), "inspect", str(wrapper)], capture_output=True,
                                  text=True, timeout=timeout, cwd=str(ROOT), env=env)
        except subprocess.TimeoutExpired:
            return {"scenario": entry.parent.name, "status": "error", "issues": [],
                    "error": f"inspect timed out after {timeout:g}s"}
    text = proc.stdout + proc.stderr
    marker = text.find("AUDIT ")
    if marker >= 0:
        payload = text[marker + len("AUDIT "):].splitlines()[0]
        try:
            issues = json.loads(payload)
        except json.JSONDecodeError:
            issues = [payload]
        return {"scenario": entry.parent.name, "status": "issues", "issues": issues, "error": ""}
    if proc.returncode != 0:
        lines = [line for line in text.splitlines() if "error" in line.lower()]
        return {"scenario": entry.parent.name, "status": "error", "issues": [],
                "error": (lines[0] if lines else text.strip()[-300:])}
    key_issues = unknown_key_issues(proc.stdout) if check_keys else []
    if key_issues:
        return {"scenario": entry.parent.name, "status": "issues", "issues": key_issues, "error": ""}
    return {"scenario": entry.parent.name, "status": "pass", "issues": [], "error": ""}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("scenarios", nargs="*", help="scenario names or .js paths")
    parser.add_argument("--all", action="store_true", help="audit every examples/scenarios entry")
    parser.add_argument("--presets", default="all",
                        help="comma-separated preset names, plus 'keys' for the engine's "
                             "unknown-key report (default: all registered presets and keys)")
    parser.add_argument("--trech", help="trech binary (default: TRECH_BIN, else newest of build/rel, build/dev)")
    parser.add_argument("--pubchem-cache", help="PubChem cache directory (default: TRECH_PUBCHEM_CACHE_DIR, "
                                                    "else the validation suite's build-local cache)")
    parser.add_argument("--timeout", type=float, default=120.0)
    parser.add_argument("--json", action="store_true", help="print a JSON report")
    args = parser.parse_args(argv)
    if not args.all and not args.scenarios:
        parser.error("name scenarios or pass --all")
    trech = find_trech(args.trech)
    entries = all_entries() if args.all else [scenario_entry(s) for s in args.scenarios]
    presets: str | list[str] = "all" if args.presets == "all" else [
        p.strip() for p in args.presets.split(",") if p.strip()]
    cache = find_pubchem_cache(args.pubchem_cache)
    results = [audit(trech, entry, presets, args.timeout, cache) for entry in entries]
    if args.json:
        print(json.dumps({"schema": "trech_flow_preset_audit_v1", "presets": presets,
                          "pubchem_cache": str(cache) if cache else None,
                          "results": results}, indent=2))
    else:
        print(f"PubChem cache: {cache if cache else 'none (engine defaults: data/pubchem)'}")
        for r in results:
            if r["status"] == "pass":
                print(f"pass    {r['scenario']}")
            elif r["status"] == "issues":
                print(f"ISSUES  {r['scenario']}")
                for issue in r["issues"]:
                    print(f"          {issue}")
            else:
                print(f"ERROR   {r['scenario']}: {r['error']}")
        counts = {k: sum(r["status"] == k for r in results) for k in ("pass", "issues", "error")}
        print(f"{counts['pass']} pass, {counts['issues']} with issues, {counts['error']} not audited")
    return 0 if all(r["status"] == "pass" for r in results) else 1


if __name__ == "__main__":
    sys.exit(main())
