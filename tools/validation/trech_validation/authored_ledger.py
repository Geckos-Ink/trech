"""Cross-check a traced run's authored-law reports against the migration ledger.

The static ledger (``tools/validation/js_law_audit.json``) names, for every scenario with a
residual authored law, the laws its run must report through ``ctx.authored`` or
``TRECH_TRACE.authored`` (``authored_laws``). A traced run (``--trace summary`` or deeper)
counts every report in the ``run attribution summary`` record's ``authored`` map; reports made
under a role (``validation``, ``reference``, ...) are counted under ``roles`` and do not count
here, because they are off the scenario's own path.

For one run directory this module finds the scenario from the ``run_start`` (or ``run_failed``)
provenance record's ``cli_args`` and compares:

- ``missing``: a ledger law the run never reported. The residual did not run (a short run, a
  parameter that switches it off) or lost its report.
- ``unlisted``: a law the run reported that the ledger does not list. The ledger is stale, or a
  new authored law entered the normal path.

States: ``ok``, ``mismatch`` (missing or unlisted laws), ``no_ledger_entry``, ``untraced`` (no
run summary) and ``unknown_scenario`` (no provenance names a script). A scenario whose authored
law runs in an external driver (``authored_outside_run``) lists no laws, so any report is
unlisted.

Usage: ``python -m trech_validation.authored_ledger <run_dir> [<run_dir> ...]``
(exit 1 unless every run is ``ok``).
"""
from __future__ import annotations

import json
import sys
from pathlib import Path
from typing import Dict, List, Optional

ROOT = Path(__file__).resolve().parents[3]
LEDGER_PATH = ROOT / "tools" / "validation" / "js_law_audit.json"
RUN_MSG = "run attribution summary"


def load_ledger(path: Path = LEDGER_PATH) -> Dict[str, Dict]:
    return json.loads(path.read_text(encoding="utf-8")).get("experiments") or {}


def scenario_of(run_dir: Path) -> Optional[str]:
    """Repository-relative entry script named by the run's first provenance record."""
    provenance = run_dir / "trech_provenance.jsonl"
    if not provenance.exists():
        return None
    for line in provenance.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        record = json.loads(line)
        for arg in record.get("cli_args") or []:
            if not str(arg).endswith(".js"):
                continue
            path = Path(arg)
            path = path if path.is_absolute() else (Path.cwd() / path)
            try:
                return path.resolve().relative_to(ROOT).as_posix()
            except ValueError:
                return Path(arg).as_posix()
    return None


def run_authored(run_dir: Path) -> Optional[Dict[str, int]]:
    """The run summary's authored-law counts (scenario path only), or None when untraced."""
    trace = run_dir / "trech_trace.jsonl"
    if not trace.exists():
        return None
    found = None
    for line in trace.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        record = json.loads(line)
        if record.get("msg") == RUN_MSG:
            found = {str(k): int(v) for k, v in ((record.get("data") or {}).get("authored") or {}).items()}
    return found


def check_run(run_dir: Path, ledger: Optional[Dict[str, Dict]] = None,
              scenario: Optional[str] = None) -> Dict:
    ledger = load_ledger() if ledger is None else ledger
    scenario = scenario or scenario_of(run_dir)
    report: Dict = {"run": run_dir.name, "scenario": scenario, "missing": [], "unlisted": []}
    if not scenario:
        report["state"] = "unknown_scenario"
        return report
    entry = ledger.get(scenario)
    if entry is None or "authored_laws" not in entry:
        report["state"] = "no_ledger_entry"
        return report
    authored = run_authored(run_dir)
    if authored is None:
        report["state"] = "untraced"
        return report
    expected = list(entry["authored_laws"])
    report["expected"] = expected
    report["reported"] = authored
    if entry.get("authored_outside_run"):
        report["outside_run"] = entry["authored_outside_run"]
    report["missing"] = [law for law in expected if authored.get(law, 0) <= 0]
    report["unlisted"] = sorted(law for law in authored if law not in expected)
    report["state"] = "mismatch" if report["missing"] or report["unlisted"] else "ok"
    return report


def main(argv: List[str]) -> int:
    if not argv:
        print(__doc__, file=sys.stderr)
        return 2
    ledger = load_ledger()
    failed = 0
    for arg in argv:
        report = check_run(Path(arg), ledger)
        ok = report["state"] == "ok"
        failed += not ok
        detail = ""
        if report["missing"]:
            detail += " missing=" + ",".join(report["missing"])
        if report["unlisted"]:
            detail += " unlisted=" + ",".join(report["unlisted"])
        print(f"{report['state']:<16} {report['scenario'] or arg}{detail}")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
