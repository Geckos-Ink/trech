#!/usr/bin/env python3
"""Engine field evolution never feeds back: the lamp's and the furnace's own output is the same
with their validation companion's `ctx.evolveField` on or off.

Each scenario runs twice on short settings, with `--param engine_field_evolution=true` and
`=false`. Checks, per scenario:
- the `false` run writes no `field_evolution` emit; the `true` run writes one per frame or tick,
  each with `feeds_back: false`, and its final summary labels the grading
  `reference_kind: "teacher"` with `independent_anchor: false`;
- every other emit is byte-identical between the two runs, in the same order (the normal path:
  the scenario's states, frames and summaries);
- the run's scores agree apart from the emit count, the per-callback emit guardrail (the
  companion reserves one emit) and the law checks the lattice methods record when they are built.

Usage: test_field_evolution_invariant.py <path to trech>
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCENARIOS = {
    "lava_lamp": ["--param", "duration_s=30", "--param", "simulation_ticks=10"],
    "glass_from_sand": ["--param", "simulation_ticks=20"],
}
# Score fields the companion's own emits and lattice builds change by design.
COMPANION_SCORE_FIELDS = {"hook_emit_count", "hooks_guardrail_max_emits_per_callback", "law_checks"}

failures: list[str] = []


def check(ok: bool, message: str) -> None:
    if not ok:
        failures.append(message)
        print("FAIL:", message, file=sys.stderr)


def run(trech: str, name: str, enabled: bool, out: Path) -> Path:
    script = ROOT / "examples" / "scenarios" / name / f"{name}.js"
    target = out / f"{name}_{'on' if enabled else 'off'}"
    cmd = [trech, "run", str(script), "--strict-config", *SCENARIOS[name],
           "--param", f"engine_field_evolution={'true' if enabled else 'false'}", "--output", str(target)]
    result = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if result.returncode != 0:
        raise SystemExit(f"{name} (field evolution {'on' if enabled else 'off'}) failed:\n{result.stderr[-2000:]}")
    return target


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    trech = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="trech_field_invariant_") as tmp:
        out = Path(tmp)
        for name in SCENARIOS:
            on, off = run(trech, name, True, out), run(trech, name, False, out)
            on_lines = (on / "trech_hook_emits.jsonl").read_text().splitlines()
            off_lines = (off / "trech_hook_emits.jsonl").read_text().splitlines()
            field = [json.loads(line) for line in on_lines if json.loads(line).get("tag") == "field_evolution"]
            normal = [line for line in on_lines if json.loads(line).get("tag") != "field_evolution"]
            check(not any(json.loads(line).get("tag") == "field_evolution" for line in off_lines),
                  f"{name}: engine_field_evolution=false still emitted field_evolution")
            check(len(field) >= 2, f"{name}: the companion emitted {len(field)} field_evolution records")
            check(all(r["payload"].get("feeds_back") is False for r in field),
                  f"{name}: a field_evolution record does not say feeds_back: false")
            summary = field[-1]["payload"].get("summary", {}) if field else {}
            check(summary.get("reference_kind") == "teacher" and summary.get("independent_anchor") is False,
                  f"{name}: the final summary does not label its teacher reference")
            check(normal == off_lines,
                  f"{name}: the normal-path emits differ with engine field evolution on ({len(normal)} vs {len(off_lines)} lines)")
            score_on = json.loads((on / "trech_scores.jsonl").read_text().splitlines()[-1])
            score_off = json.loads((off / "trech_scores.jsonl").read_text().splitlines()[-1])
            differing = {k for k in set(score_on) | set(score_off) if score_on.get(k) != score_off.get(k)}
            check(differing <= COMPANION_SCORE_FIELDS,
                  f"{name}: scores differ beyond the companion's own fields: {sorted(differing - COMPANION_SCORE_FIELDS)}")
            print(f"{name}: {len(normal)} normal-path emits identical, {len(field)} field_evolution emits, "
                  f"score fields that differ: {sorted(differing)}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
