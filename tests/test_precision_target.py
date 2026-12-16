#!/usr/bin/env python3
"""`run.precisionTarget` stops a Geant4 run once its event-deposit mean is precise enough.

The engine adds each event's total deposited energy and ends the run (softly, after that event)
once the standard error of the mean is at most `relativeStderr` of the mean, after at least
`minEvents` events; `nEvents` stays the upper limit. The run uses a serial kernel, so the stop is
a function of seed and config and strict runs replay byte for byte.

Checks, on real serial Geant4 runs:
- a strict 5% target stops early with stop_reason "precision_target", its achieved relative
  standard error is at most 5% and equals the run's own system_event_edep_stderr_mev / mean, and
  a second run is byte-identical (scores; provenance apart from its paths);
- `--precision-target 0.05` on a config without a target gives the same run;
- an unreachable target runs every event (stop_reason "event_limit", reached false);
- events that deposit nothing never reach it (achieved null);
- run.threads > 1 with a target is refused (exit 1);
- a run without a target keeps its score shape (no precision_target, stop_reason, requested_events);
- a volume target (`precisionTarget.volume`, 2026-12-01; 10% on a 30 mm water slab, whose sparse
  deposits a 5% target does not reach in 4000 events) watches that scoreEdep volume's per-event
  deposit: it stops early, its achieved error equals the volume's own volume_event_edep
  stderr/mean, scores and provenance name tally "volume_event_edep_mev" and the volume, and
  `--precision-volume` gives the same run; a volume that is unknown or not scored, or a volume
  with no target, is refused (exit 1);
- a transmitted-fraction target (`precisionTarget.tally: "primaries_transmitted_fraction"`,
  2026-12-02; one 50 keV gamma per event, about 44% of which leave the water world) watches the fraction of each event's primaries that
  reach the world boundary: it stops early, its mean equals the run's
  primaries_transmitted_fraction, its achieved error equals the binomial sqrt(p(1-p)/(n-1))/p of
  that run, scores carry `mean` (not `mean_mev`) and provenance names the tally; the same tally
  with a volume (in the config or as --precision-volume) is refused (exit 1);
- `--precision-tally primaries_transmitted_fraction` gives the same run as the config block, and
  `--precision-tally primaries_uncollided_fraction` (1 MeV photons, about half of which cross the
  water world without interacting) stops on the mean equal to the run's
  primaries_uncollided_fraction with the binomial achieved error; the flag without a target or
  with an unknown name is refused (exit 1);
- a volume-hit target (`tally: "volume_hit_fraction"` with `volume`, 2026-12-02; 1 MeV photons
  through a 30 mm scored water slab) watches whether each event deposited anything in the slab:
  it stops early, its mean equals 1 - the slab's own zero_fraction, its achieved error is the
  binomial one, `--precision-tally volume_hit_fraction --precision-volume slab` gives the same run,
  and the tally without a volume is refused (exit 1).

Usage: test_precision_target.py <path to trech>
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path


def config(target=None, particle="gamma", events=4000, threads=None, volume=None, slab=None,
           tally=None, energy=1.0) -> dict:
    run = {"nEvents": events, "seed": 11}
    if target is not None:
        run["precisionTarget"] = {"relativeStderr": target, "minEvents": 30}
        if volume is not None:
            run["precisionTarget"]["volume"] = volume
        if tally is not None:
            run["precisionTarget"]["tally"] = tally
    if threads is not None:
        run["threads"] = threads
    cfg = {"environment": {"worldSizeMm": 200, "worldMaterial": "G4_WATER"},
           "beam": {"particle": particle, "energyMeV": energy, "direction": [0, 0, 1]},
           "run": run, "determinism": {"mode": "strict"}}
    if slab is not None:  # a scored (or unscored) water slab across the beam
        cfg["geometry"] = {"volumes": [{"name": "slab", "material": "G4_WATER", "scoreEdep": slab,
                                        "shape": {"type": "box", "sizeMm": [150.0, 150.0, 30.0]},
                                        "placement": {"parent": "world", "positionMm": [0, 0, 0]}}]}
    return cfg


def run(trech: str, work: Path, name: str, cfg: dict, *flags: str):
    script = work / f"{name}.js"
    script.write_text("globalThis.TRECH_CONFIG = " + json.dumps(cfg) + ";\n")
    out = work / name
    proc = subprocess.run([trech, "run", str(script), "--output", str(out), *flags],
                          capture_output=True, text=True, timeout=600)
    scores = [json.loads(l) for l in (out / "trech_scores.jsonl").read_text().splitlines()] \
        if (out / "trech_scores.jsonl").exists() else []
    return proc, out, (scores[-1] if scores else {})


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    trech = sys.argv[1]
    problems, checks = [], []

    def expect(ok: bool, message: str) -> None:
        checks.append(message)
        print(("PASS " if ok else "FAIL ") + message)
        if not ok:
            problems.append(message)

    with tempfile.TemporaryDirectory(prefix="trech_precision_") as tmp:
        work = Path(tmp)
        proc, out, s = run(trech, work, "target", config(0.05))
        target = s.get("precision_target") or {}
        expect(proc.returncode == 0 and s.get("stop_reason") == "precision_target"
               and 30 <= s.get("n_events", 0) < 4000 and s.get("requested_events") == 4000,
               f"5% target stops early ({s.get('n_events')} of 4000 events, {s.get('stop_reason')})")
        achieved = target.get("achieved_relative_stderr")
        own = s.get("system_event_edep_stderr_mev", 0) / s.get("system_event_edep_mean_mev", 1)
        expect(target.get("reached") is True and achieved is not None and achieved <= 0.05
               and abs(achieved - own) <= 1e-12 * own and target.get("events") == s.get("n_events"),
               f"achieved {achieved} <= 0.05 and equals the run's own stderr/mean {own}")
        _, again, _ = run(trech, work, "target_replay", config(0.05))
        same = (out / "trech_scores.jsonl").read_bytes() == (again / "trech_scores.jsonl").read_bytes()
        prov = [json.loads(l) for l in (out / "trech_provenance.jsonl").read_text().splitlines()]
        prov2 = [json.loads(l) for l in (again / "trech_provenance.jsonl").read_text().splitlines()]
        # The replay runs the same config from a script of another name, so the scenario_sources
        # entry path and file names differ by design; the scripts' contents must not.
        contents = [[f.get("sha256") for f in (record.pop("scenario_sources", None) or {}).get("sources", [])]
                    for record in prov + prov2]
        for record in prov + prov2:
            record.pop("cli_args", None)
            record.pop("output_dir", None)
        expect(same and prov == prov2 and contents[:len(prov)] == contents[len(prov):] and all(contents),
               "strict replay is identical (score bytes, provenance, script contents)")
        end = prov[-1]
        expect(end.get("stop_reason") == "precision_target" and end.get("precision_target", {}).get("reached")
               and prov[0].get("precision_target") == {"relative_stderr": 0.05, "min_events": 30},
               "provenance records the target and why the run stopped")

        _, _, flagged = run(trech, work, "flag", config(None), "--precision-target", "0.05")
        expect(flagged.get("n_events") == s.get("n_events")
               and flagged.get("precision_target") == s.get("precision_target"),
               "--precision-target gives the same run as the config block")

        _, _, never = run(trech, work, "unreachable", config(0.001, events=60))
        expect(never.get("n_events") == 60 and never.get("stop_reason") == "event_limit"
               and (never.get("precision_target") or {}).get("reached") is False,
               "an unreachable target runs every event (event_limit)")

        _, _, empty = run(trech, work, "geantino", config(0.05, particle="geantino", events=40))
        et = empty.get("precision_target") or {}
        expect(empty.get("n_events") == 40 and et.get("reached") is False
               and et.get("achieved_relative_stderr") is None,
               "events that deposit nothing never reach the target (achieved null)")

        proc, _, _ = run(trech, work, "threads", config(0.05, threads=2))
        expect(proc.returncode == 1 and "run.threads must be 0 or 1" in proc.stderr,
               "a multi-threaded precision target is refused")

        _, _, plain = run(trech, work, "plain", config(None, events=20))
        expect(plain.get("n_events") == 20 and not ({"precision_target", "stop_reason", "requested_events"} & set(plain)),
               "a run without a target keeps its score shape")
        proc, vout, v = run(trech, work, "volume", config(0.1, volume="slab", slab=True))
        vt = v.get("precision_target") or {}
        own_slab = ((v.get("volume_event_edep") or {}).get("slab") or {})
        own_rel = own_slab.get("stderr_mev", 0) / own_slab.get("mean_mev", 1) if own_slab.get("mean_mev") else None
        expect(proc.returncode == 0 and v.get("stop_reason") == "precision_target" and vt.get("reached") is True
               and vt.get("tally") == "volume_event_edep_mev" and vt.get("volume") == "slab"
               and own_rel is not None and abs(vt.get("achieved_relative_stderr", -1) - own_rel) <= 1e-12 * own_rel
               and abs(vt.get("mean_mev", -1) - own_slab.get("mean_mev")) <= 1e-12 * own_slab.get("mean_mev"),
               f"a volume target stops on the slab's own per-event deposit ({v.get('n_events')} events, "
               f"achieved {vt.get('achieved_relative_stderr')} = slab stderr/mean {own_rel})")
        _, _, total_slab = run(trech, work, "volume_total", config(0.1, slab=True))
        expect(total_slab.get("n_events") != v.get("n_events")
               and (total_slab.get("precision_target") or {}).get("tally") == "event_edep_mev",
               f"the volume tally is not the total ({total_slab.get('n_events')} vs {v.get('n_events')} events)")
        vprov = [json.loads(l) for l in (vout / "trech_provenance.jsonl").read_text().splitlines()]
        expect(vprov[0].get("precision_target") == {"relative_stderr": 0.1, "min_events": 30,
                                                    "tally": "volume_event_edep_mev", "volume": "slab"}
               and (vprov[-1].get("precision_target") or {}).get("volume") == "slab",
               "provenance names the volume tally")
        _, _, vflag = run(trech, work, "volume_flag", config(0.1, slab=True), "--precision-volume", "slab")
        expect(vflag.get("n_events") == v.get("n_events") and vflag.get("precision_target") == vt,
               "--precision-volume gives the same run as the config block")
        for name, cfg, flags, message in [
                ("volume_unknown", config(0.05, volume="nowhere", slab=True), (), "is not a geometry volume with scoreEdep"),
                ("volume_unscored", config(0.05, volume="slab", slab=False), (), "is not a geometry volume with scoreEdep"),
                ("volume_no_target", config(None, slab=True), ("--precision-volume", "slab"), "needs a precision target")]:
            proc, _, _ = run(trech, work, name, cfg, *flags)
            expect(proc.returncode == 1 and message in proc.stderr, f"{name} is refused ({message})")
        proc, fout, f = run(trech, work, "fraction", config(0.05, tally="primaries_transmitted_fraction", energy=0.05))
        ft = f.get("precision_target") or {}
        n, p = f.get("n_events") or 0, f.get("primaries_transmitted_fraction")
        binomial = (p * (1 - p) / (n - 1)) ** 0.5 / p if n > 1 and p else None
        expect(proc.returncode == 0 and f.get("stop_reason") == "precision_target" and ft.get("reached") is True
               and ft.get("tally") == "primaries_transmitted_fraction" and "mean_mev" not in ft
               and f.get("primaries_emitted") == n and abs(ft.get("mean", -1) - p) <= 1e-12
               and binomial is not None and abs(ft.get("achieved_relative_stderr", -1) - binomial) <= 1e-9 * binomial
               and 0 < p < 1 and ft.get("achieved_relative_stderr") <= 0.05,
               f"a transmitted-fraction target stops on the per-event transmitted fraction ({n} events, "
               f"p={p}, achieved {ft.get('achieved_relative_stderr')} vs binomial {binomial})")
        fprov = [json.loads(l) for l in (fout / "trech_provenance.jsonl").read_text().splitlines()]
        expect(fprov[0].get("precision_target") == {"relative_stderr": 0.05, "min_events": 30,
                                                    "tally": "primaries_transmitted_fraction"},
               "provenance names the transmitted-fraction tally")
        _, _, fflag = run(trech, work, "fraction_flag", config(0.05, energy=0.05),
                          "--precision-tally", "primaries_transmitted_fraction")
        expect(fflag.get("n_events") == n and fflag.get("precision_target") == ft,
               "--precision-tally gives the same run as the config block")
        proc, _, u = run(trech, work, "uncollided", config(0.05), "--precision-tally", "primaries_uncollided_fraction")
        ut = u.get("precision_target") or {}
        un, up = u.get("n_events") or 0, u.get("primaries_uncollided_fraction")
        ubin = (up * (1 - up) / (un - 1)) ** 0.5 / up if un > 1 and up else None
        expect(proc.returncode == 0 and u.get("stop_reason") == "precision_target"
               and ut.get("tally") == "primaries_uncollided_fraction" and 0 < up < 1
               and abs(ut.get("mean", -1) - up) <= 1e-12 and ubin is not None
               and abs(ut.get("achieved_relative_stderr", -1) - ubin) <= 1e-9 * ubin,
               f"an uncollided-fraction target stops on the per-event uncollided fraction ({un} events, "
               f"p={up}, achieved {ut.get('achieved_relative_stderr')} vs binomial {ubin})")
        proc, hout, h = run(trech, work, "hit", config(0.05, volume="slab", slab=True, tally="volume_hit_fraction"))
        ht = h.get("precision_target") or {}
        hn = h.get("n_events") or 0
        zero = ((h.get("volume_event_edep") or {}).get("slab") or {}).get("zero_fraction")
        hp = 1 - zero if zero is not None else None
        hbin = (hp * (1 - hp) / (hn - 1)) ** 0.5 / hp if hn > 1 and hp else None
        expect(proc.returncode == 0 and h.get("stop_reason") == "precision_target" and ht.get("reached") is True
               and ht.get("tally") == "volume_hit_fraction" and ht.get("volume") == "slab" and "mean_mev" not in ht
               and hp is not None and 0 < hp < 1 and abs(ht.get("mean", -1) - hp) <= 1e-12
               and hbin is not None and abs(ht.get("achieved_relative_stderr", -1) - hbin) <= 1e-9 * hbin,
               f"a volume-hit target stops on the share of events with a slab deposit ({hn} events, "
               f"p={hp}, achieved {ht.get('achieved_relative_stderr')} vs binomial {hbin})")
        hprov = [json.loads(l) for l in (hout / "trech_provenance.jsonl").read_text().splitlines()]
        expect(hprov[0].get("precision_target") == {"relative_stderr": 0.05, "min_events": 30,
                                                    "tally": "volume_hit_fraction", "volume": "slab"},
               "provenance names the volume-hit tally and its volume")
        _, _, hflag = run(trech, work, "hit_flag", config(0.05, slab=True),
                          "--precision-tally", "volume_hit_fraction", "--precision-volume", "slab")
        expect(hflag.get("n_events") == hn and hflag.get("precision_target") == ht,
               "--precision-tally volume_hit_fraction gives the same run as the config block")
        for name, cfg, flags, message in [
                ("hit_no_volume", config(0.05, slab=True, tally="volume_hit_fraction"), (), "needs volume"),
                ("hit_flag_no_volume", config(0.05, slab=True), ("--precision-tally", "volume_hit_fraction"),
                 "'volume_hit_fraction' needs volume"),
                ("tally_flag_no_target", config(None), ("--precision-tally", "primaries_uncollided_fraction"),
                 "needs a precision target"),
                ("tally_flag_unknown", config(0.05), ("--precision-tally", "photons"), "run.precisionTarget.tally must be"),
                ("fraction_volume", config(0.05, volume="slab", slab=True, tally="primaries_transmitted_fraction"),
                 (), "applies to a deposit tally"),
                ("fraction_volume_flag", config(0.05, slab=True, tally="primaries_transmitted_fraction"),
                 ("--precision-volume", "slab"), "applies to a deposit tally"),
                ("tally_unknown", config(0.05, tally="photons"), (), "run.precisionTarget.tally must be")]:
            proc, _, _ = run(trech, work, name, cfg, *flags)
            expect(proc.returncode == 1 and message in proc.stderr, f"{name} is refused ({message})")
    print(f"{len(checks) - len(problems)}/{len(checks)} precision-target checks passed")
    return 1 if problems else 0


if __name__ == "__main__":
    raise SystemExit(main())
