#!/usr/bin/env python3
"""``trech lab`` restart handshake through a real Geant4 kernel: patch status, restart notices,
``--patches`` and per-batch ``--viz`` capture.

A copy of ``examples/lab/live_hook_tuning.js`` runs in an interactive session (stdin, as Studio
drives it) with ``--viz-all``:

1. The first batch writes ``trech_viz_scene.json`` (beam 1.25 MeV) and non-empty trajectories.
2. A kernel-bound parameter (``beam_energy_mev``) is refused with a ``lab_restart_required``
   status (trigger ``params``) before the ``lab error`` line; the session stays up.
3. A hook-only parameter is accepted as a new script generation and the next batch still
   captures (the capture override is kept on re-evaluation, so the kernel is unchanged).
4. A seed patch prints ``lab_patch`` with ``restart_required: false`` and its batch runs; a beam
   patch prints ``restart_required: true`` and a batch on it is refused, the session staying up.
5. A restart with ``--patches`` (both patches) builds its kernel from the patched config: the
   batch's provenance config and viz scene carry 2.0 MeV and seed 5, and later re-evaluations
   replay the patches.
6. ``--patches`` outside lab mode, and a file holding a non-object, are refused.

Usage: test_lab_patches.py <path to trech> <path to examples/lab/live_hook_tuning.js>
"""

from __future__ import annotations

import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Callable, List


def fail(message: str) -> None:
    print(message, file=sys.stderr)
    raise SystemExit(1)


def until(proc: subprocess.Popen, done: Callable[[str], bool], seen: List[str]) -> str:
    """Read merged output lines until one satisfies ``done``; returns that line."""
    assert proc.stdout is not None
    for raw in proc.stdout:
        line = raw.rstrip("\n")
        while line.startswith("trech-lab> "):
            line = line[len("trech-lab> "):]
        seen.append(line)
        if done(line):
            return line
    fail("lab exited early:\n" + "\n".join(seen[-30:]))
    return ""


def send(proc: subprocess.Popen, command: dict) -> None:
    assert proc.stdin is not None
    proc.stdin.write(json.dumps(command) + "\n")
    proc.stdin.flush()


def phase(line: str, name: str) -> dict | None:
    if not line.startswith("{"):
        return None
    try:
        obj = json.loads(line)
    except json.JSONDecodeError:
        return None
    return obj if isinstance(obj, dict) and obj.get("phase") == name else None


def batch(proc: subprocess.Popen, seen: List[str], events: int = 20) -> None:
    send(proc, {"action": "simulate", "events": events})
    until(proc, lambda line: phase(line, "lab_round_plan") is not None, seen)


def scene_energy(out: Path) -> float:
    scene = json.loads((out / "trech_viz_scene.json").read_text(encoding="utf-8"))
    return float(scene["beams"][0]["energy_mev"])


def last_config(out: Path) -> dict:
    records = [json.loads(line) for line in (out / "trech_provenance.jsonl").read_text().splitlines() if line]
    return json.loads([r for r in records if "config_json" in r][-1]["config_json"])


def start(trech: str, scenario: Path, out: Path, *extra: str) -> subprocess.Popen:
    return subprocess.Popen([trech, "lab", str(scenario), "--viz-all", "--output", str(out), *extra],
                            cwd=scenario.parent, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, bufsize=1)


def main() -> int:
    if len(sys.argv) != 3:
        fail(__doc__ or "usage")
    trech, example = sys.argv[1], Path(sys.argv[2])
    with tempfile.TemporaryDirectory(prefix="trech_lab_patches_") as tmp:
        root = Path(tmp)
        scenario = root / example.name
        shutil.copyfile(example, scenario)
        out = root / "out"
        seen: List[str] = []
        proc = start(trech, scenario, out)
        try:
            batch(proc, seen)
            if scene_energy(out) != 1.25:
                fail(f"first batch scene energy {scene_energy(out)}, expected 1.25")
            trajectories = (out / "trech_viz_trajectories.jsonl").read_text().splitlines()
            if not trajectories:
                fail("--viz-all in a lab batch wrote no trajectories")

            # 2. A kernel-bound parameter: a restart notice, then the refusal.
            send(proc, {"action": "params", "values": {"beam_energy_mev": 3.0}})
            notice = phase(until(proc, lambda line: phase(line, "lab_restart_required") is not None, seen),
                           "lab_restart_required")
            if notice["trigger"] != "params" or notice["changes"] != {"beam_energy_mev": 3.0}:
                fail(f"unexpected restart notice {notice}")
            until(proc, lambda line: line.startswith("lab error: re-evaluation refused"), seen)

            # 3. A hook-only parameter keeps the kernel, and the capture.
            send(proc, {"action": "params", "values": {"edep_threshold_mev": 0.2}})
            until(proc, lambda line: "script generation 2" in line, seen)
            before = (out / "trech_viz_scene.json").stat().st_mtime_ns
            batch(proc, seen)
            if not last_config(out).get("viz", {}).get("enable"):
                fail("a re-evaluated generation lost the --viz capture")
            if (out / "trech_viz_scene.json").stat().st_mtime_ns == before:
                fail("the batch after a re-evaluation did not rewrite the viz scene")

            # 4. Patch statuses.
            send(proc, {"action": "patch", "patch": {"run": {"seed": 5}}})
            status = phase(until(proc, lambda line: phase(line, "lab_patch") is not None, seen), "lab_patch")
            if status != {"phase": "lab_patch", "changed": True, "patches": 1, "restart_required": False}:
                fail(f"unexpected seed patch status {status}")
            batch(proc, seen)
            send(proc, {"action": "patch", "patch": {"beam": {"energyMeV": 2.0}}})
            status = phase(until(proc, lambda line: phase(line, "lab_patch") is not None, seen), "lab_patch")
            if status != {"phase": "lab_patch", "changed": True, "patches": 2, "restart_required": True}:
                fail(f"unexpected beam patch status {status}")
            send(proc, {"action": "simulate", "events": 20})
            until(proc, lambda line: line.startswith("lab error:") and "restart the lab session" in line, seen)
            send(proc, {"action": "quit"})
            proc.wait(timeout=60)
        finally:
            if proc.poll() is None:
                proc.kill()

        # 5. Restart with both patches.
        patches = root / "patches.json"
        patches.write_text(json.dumps([{"run": {"seed": 5}}, {"beam": {"energyMeV": 2.0}}]), encoding="utf-8")
        restarted = root / "restarted"
        seen = []
        proc = start(trech, scenario, restarted, "--patches", str(patches))
        try:
            until(proc, lambda line: line.startswith("Applied 2 patch(es) from"), seen)
            batch(proc, seen)
            config = last_config(restarted)
            if config["beam"]["energyMeV"] != 2.0 or config["run"]["seed"] != 5 or scene_energy(restarted) != 2.0:
                fail(f"restart did not apply the patches: beam {config['beam']}, seed {config['run']['seed']}")
            send(proc, {"action": "params", "values": {"edep_threshold_mev": 0.3}})
            until(proc, lambda line: "script generation 2" in line, seen)
            batch(proc, seen)
            if last_config(restarted)["beam"]["energyMeV"] != 2.0:
                fail("a re-evaluation after the restart dropped the patches")
            send(proc, {"action": "quit"})
            proc.wait(timeout=60)
        finally:
            if proc.poll() is None:
                proc.kill()

        # 6. Refusals.
        run = subprocess.run([trech, "run", str(scenario), "--patches", str(patches)],
                             capture_output=True, text=True)
        if run.returncode == 0 or "--patches is only supported in lab mode" not in run.stderr:
            fail(f"--patches outside lab mode was not refused: {run.stderr}")
        bad = root / "bad.json"
        bad.write_text("[1]", encoding="utf-8")
        lab = subprocess.run([trech, "lab", str(scenario), "--patches", str(bad), "--output", str(root / "bad")],
                             input='{"action":"quit"}\n', capture_output=True, text=True, cwd=scenario.parent)
        if lab.returncode == 0 or "--patches must hold JSON objects" not in lab.stderr:
            fail(f"a non-object patch was not refused: {lab.stderr}")
    print("lab patches: restart notices, patch statuses, --patches restart and per-batch capture ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
