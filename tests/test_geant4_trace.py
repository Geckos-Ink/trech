"""Engine trace, Geant4 side: a real kernel reports when and how it simulated.

    python3 tests/test_geant4_trace.py <trech>

Runs one small scenario untraced and traced at `trace` level, serial and with two worker threads,
and checks that the trace is observation-only (identical scores and emits; with two workers the
emit order is compared as a set, see the runtime roadmap's strict-MT replay item) and complete:
kernel/run/event records, one track record per tallied track, one step record per tallied step,
per-process tallies that sum to the event step counts, and the `run_end` provenance reference.

Since 2026-12-01 it also checks the trace's account of what sampled an interaction, on a serial
20 MeV neutron run in water with one volume of an unknown material under an unknown parent:
every hadronic step record names its model (or model candidates), target nucleus and
cross-section data set, the `geant4.steps_by_model` / `geant4.steps_by_xs_dataset` tallies sum to
the hadronic step counts, each geometry resolution issue in provenance has a matching
"geometry substitution" record and `geant4.geometry_issues` tally, and the traced run's scores
equal the untraced run's. A zero-energy proton is killed without a defining process, and its
step says why (`no_process_reason`).
"""

from __future__ import annotations

import collections
import json
import subprocess
import sys
import tempfile
from pathlib import Path

SCENARIO = """
globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: 100.0, worldMaterial: "G4_WATER" },
  beam: { particle: "gamma", energyMeV: 0.5 },
  run: { nEvents: 4, seed: 4242, threads: THREADS },
  determinism: { mode: "strict" },
  hooks: { registered: ["onEventEnd"] },
};
globalThis.TRECH_HOOKS = {
  onEventEnd(ctx) { ctx.emit("edep", { id: ctx.event.id, edep: ctx.event.edepMeV }); },
};
"""


def run(trech: str, script: Path, out: Path, *extra: str) -> str:
    result = subprocess.run([trech, "run", str(script), "--output", str(out), *extra],
                            capture_output=True, text=True, timeout=240)
    if result.returncode != 0:
        raise SystemExit(f"trech run failed ({result.returncode}):\n{result.stderr[-3000:]}")
    return result.stderr


def lines(path: Path):
    return [json.loads(line) for line in path.read_text().splitlines() if line.strip()]


def check(trech: str, root: Path, threads: int) -> None:
    script = root / f"g4trace_{threads}.js"
    script.write_text(SCENARIO.replace("THREADS", str(threads)))
    off, on = root / f"off_{threads}", root / f"on_{threads}"
    run(trech, script, off)
    stderr = run(trech, script, on, "--trace", "trace")
    for name in ("trech_scores.jsonl", "trech_hook_emits.jsonl", "trech_event_scores.jsonl"):
        a, b = off / name, on / name
        if not (a.exists() or b.exists()):
            continue
        if name == "trech_hook_emits.jsonl" and threads > 1:
            # With several workers the emit order still follows worker scheduling (on V8 even
            # between two untraced runs): the open strict-MT replay item in the runtime roadmap.
            # Every emitted value must still be identical.
            assert sorted(a.read_text().splitlines()) == sorted(b.read_text().splitlines()), \
                f"{name} content differs traced vs untraced ({threads} threads)"
            continue
        assert a.read_bytes() == b.read_bytes(), f"{name} differs traced vs untraced ({threads} threads)"

    records = lines(on / "trech_trace.jsonl")
    by = collections.Counter((r["cat"], r["msg"]) for r in records if r["cat"].startswith("geant4"))
    summary = records[-1]["data"]
    tallies = summary["tallies"]
    assert by[("geant4", "kernel initialized")] == 1, by
    kernel = next(r["data"] for r in records if r["msg"] == "kernel initialized")
    assert kernel["physics_list"].startswith("QBBC") and kernel["placed_volumes"] >= 1, kernel
    start = next(r["data"] for r in records if r["msg"] == "run start (beamOn)")
    assert start["events"] == 4 and start["sources"][0]["particle"] == "gamma", start
    assert by[("geant4", "event simulated")] == 4 and tallies["geant4.events"]["simulated"] == 4

    tracks = sum(tallies["geant4.tracks_by_particle"].values())
    steps = sum(tallies["geant4.steps_by_process"].values())
    assert tallies["geant4.tracks_by_particle"].get("gamma", 0) >= 4, tallies
    assert by[("geant4_track", "track start")] == tracks == by[("geant4_track", "track end")], (by, tracks)
    step_records = sum(1 for r in records if r["cat"] == "geant4_step")
    assert step_records == steps, (step_records, steps)
    event_steps = sum(r["data"]["steps"] for r in records if r["msg"] == "event simulated")
    assert event_steps == steps, (event_steps, steps)
    assert sum(tallies["geant4.steps_by_volume"].values()) == steps
    assert "Geant4 simulated 4 events" in summary["verdict"], summary["verdict"]
    assert "geant4.steps_by_process:" in stderr

    seen = next(r["data"] for r in records if r["msg"] == "run end")["particles_seen"]
    assert "gamma" in seen, seen
    processes = [r["data"] for r in records if r["msg"] == "physics processes" and r["data"]["particle"] == "gamma"]
    # QBBC wraps the gamma EM processes in GammaGeneralProc; steps still name compt/phot.
    names = {p["name"] for p in processes[0]["processes"]} if processes else set()
    assert "Transportation" in names and len(names) >= 2, processes

    provenance = lines(on / "trech_provenance.jsonl")
    ref = [r for r in provenance if r["phase"] == "run_end"][-1]["trace"]
    assert ref["schema"] == "trech_trace_ref_v1" and ref["totals"]["emits"] == 4, ref
    assert all("trace" not in r for r in lines(off / "trech_provenance.jsonl"))
    print(f"geant4 trace ({threads} thread(s)): {tracks:.0f} tracks, {steps:.0f} steps, ok")


HADRONIC = """
globalThis.TRECH_CONFIG = {
  environment: { worldSizeMm: 400.0, worldMaterial: "G4_WATER" },
  beam: { particle: "PARTICLE", energyMeV: ENERGY, direction: [0, 0, 1] },
  run: { nEvents: EVENTS, seed: 3 },
  determinism: { mode: "strict" },
  geometry: { volumes: [{ name: "odd", material: "G4_UNOBTAINIUM",
                          shape: { type: "box", sizeMm: [10, 10, 10] },
                          placement: { parent: "nowhere", positionMm: [0, 150, 0] } }] },
};
"""


def check_hadronic(trech: str, root: Path) -> None:
    script = root / "hadronic.js"
    script.write_text(HADRONIC.replace("PARTICLE", "neutron").replace("ENERGY", "20").replace("EVENTS", "20"))
    off, on = root / "had_off", root / "had_on"
    run(trech, script, off)
    run(trech, script, on, "--trace", "trace")
    assert (off / "trech_scores.jsonl").read_bytes() == (on / "trech_scores.jsonl").read_bytes(), \
        "hadronic trace changed the scores"
    records = lines(on / "trech_trace.jsonl")
    tallies = records[-1]["data"]["tallies"]
    hadronic = collections.Counter()
    for r in records:
        if r["cat"] != "geant4_step" or r["msg"] not in ("hadElastic", "neutronInelastic", "nCapture"):
            continue
        d = r["data"]
        assert ("model" in d or "model_candidates" in d) and "xs_dataset" in d and d["target"]["z"] in (1, 8), d
        hadronic[r["msg"]] += 1
    steps = tallies["geant4.steps_by_process"]
    assert hadronic and all(steps[p] == n for p, n in hadronic.items()), (hadronic, steps)
    for name in ("geant4.steps_by_model", "geant4.steps_by_xs_dataset"):
        per_process = collections.Counter()
        for key, n in tallies[name].items():
            per_process[key.split("/", 1)[0]] += n
        assert {p: per_process[p] for p in hadronic} == dict(hadronic), (name, tallies[name], hadronic)
    assert tallies["geant4.steps_by_model"].get("neutronInelastic/Binary Cascade", 0) > 0, tallies["geant4.steps_by_model"]
    assert tallies["geant4.steps_by_model"].get("hadElastic/hElasticCHIPS", 0) > 0, tallies["geant4.steps_by_model"]

    issues = lines(on / "trech_provenance.jsonl")[0]["geometry_resolution"]["issues"]
    mirrored = [r["data"] for r in records if r["msg"] == "geometry substitution"]
    assert {(i["kind"], i["reason"]) for i in issues} == {(m["kind"], m["reason"]) for m in mirrored} \
        and len(issues) == len(mirrored) >= 2, (issues, mirrored)
    assert tallies["geant4.geometry_issues"] == dict(collections.Counter(i["kind"] for i in issues)), tallies

    stopped = root / "stopped.js"
    stopped.write_text(HADRONIC.replace("PARTICLE", "proton").replace("ENERGY", "0").replace("EVENTS", "2"))
    out = root / "stopped"
    run(trech, stopped, out, "--trace", "trace")
    records = lines(out / "trech_trace.jsonl")
    reasons = [r["data"].get("no_process_reason") for r in records if r["cat"] == "geant4_step"]
    assert reasons == ["stopped_without_at_rest_process"] * 2, reasons
    assert records[-1]["data"]["tallies"]["geant4.no_process_steps_by_particle"] == {"proton": 2}
    print(f"geant4 hadronic trace: {dict(hadronic)} hadronic steps, {len(issues)} geometry issues, ok")


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    with tempfile.TemporaryDirectory(prefix="trech_geant4_trace_") as tmp:
        for threads in (1, 2):
            check(sys.argv[1], Path(tmp), threads)
        check_hadronic(sys.argv[1], Path(tmp))
    return 0


if __name__ == "__main__":
    sys.exit(main())
