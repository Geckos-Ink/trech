"""Build the glass furnace's frozen chemistry-odds learner and publish it into data/.

The furnace's ``learn_domains=learn`` mode trains a second online learner, ``furnace_chemistry``,
on the per-channel step odds its chemistry operator drew with (``ctx.react`` ``report_hazards``).
This runs one warm-started pass over the training furnace temperatures (each run starts from the
previous run's state, reservoir rows included), extracts the final state from the last run's
``domain_learning_chemistry`` emit, strips the rows and writes:

* ``--out`` (default ``data/glass_furnace_domain_learner/chemistry.json``), the frozen law that
  ``learn_domains=deploy`` with ``chemistry_learner_model`` loads, and
* ``<out stem>.build_record.json`` beside it: training points, runs, the state's SHA-256, domain
  and call counts.

``--reuse-runs`` adopts existing run directories ``<campaign>/train_<T>`` instead of running them
(they must have been produced with the same parameters). Held-out grading is the validation
suite's ``glass_chemistry_learner_deploy_held_out_1820k``, never part of training.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from pathlib import Path

from trech_torch import domain_learner as dl

ROOT = Path(__file__).resolve().parents[2]
SCENARIO = "examples/scenarios/glass_from_sand/glass_from_sand.js"
LEARNER, TAG = "furnace_chemistry", "domain_learning_chemistry"
TRAIN = [1500, 1600, 1700, 1750, 1880]
BASE = {"learn_domains": "learn", "grouping": "declared"}


def run(binary: Path, out: Path, params: dict) -> None:
    command = [str(binary), "run", SCENARIO]
    for key, value in params.items():
        command += ["--param", f"{key}={json.dumps(value)}"]
    command += ["--output", str(out)]
    with open(str(out) + ".log", "w") as log:
        subprocess.run(command, cwd=ROOT, check=True, stdout=log, stderr=subprocess.STDOUT)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/dev/trech")
    parser.add_argument("--campaign", type=Path, required=True, help="directory for the training runs")
    parser.add_argument("--out", type=Path, default=ROOT / "data/glass_furnace_domain_learner/chemistry.json")
    parser.add_argument("--train", type=float, nargs="+", default=TRAIN)
    parser.add_argument("--reuse-runs", action="store_true")
    args = parser.parse_args(argv)
    campaign = args.campaign.resolve()
    campaign.mkdir(parents=True, exist_ok=True)
    runs, state_path = [], None
    for temperature in args.train:
        run_dir = campaign / f"train_{int(temperature)}"
        params = dict(BASE, furnace_temperature_k=temperature)
        if state_path is not None:
            params["chemistry_learner_model"] = str(state_path)
        if not args.reuse_runs:
            run(args.binary, run_dir, params)
        runs.append(run_dir)
        state_path = campaign / f"state_{int(temperature)}.json"
        if not args.reuse_runs or not state_path.exists():
            dl.extract(runs, LEARNER, state_path, keep_rows=True, tag=TAG)
        print(f"trained {temperature:g} K", flush=True)

    state = dl.strip_rows(dl.final_state(runs[-1], LEARNER, TAG))
    root = str(ROOT) + "/"
    state["provenance"] = {"tool": "tools/torch/build_furnace_chemistry_learner.py", "learner": LEARNER,
                           "emit_tag": TAG, "runs": [str(r).replace(root, "") for r in runs],
                           "final_run_emits_sha256": dl.sha256(runs[-1] / "trech_hook_emits.jsonl"),
                           "rows_kept": False}
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(state, separators=(",", ":")) + "\n")
    record = {
        "schema": "trech_domain_learner_build_v1",
        "state": str(args.out.resolve()).replace(root, ""),
        "state_sha256": hashlib.sha256(args.out.read_bytes()).hexdigest(),
        "scenario": "furnace",
        "learner": LEARNER,
        "targets": state["targets"],
        "features": state["features"],
        "operating_point": "furnace_temperature_k",
        "train": args.train,
        "test": [1820],
        "passes": 1,
        "params": BASE,
        "domains": len(state["leaves"]),
        "calls": state["calls"],
        "lineage_entries": len(state["lineage"]),
        "runs": [str(r).replace(root, "") for r in runs],
        "command": "PYTHONPATH=tools/torch build/render-venv/bin/python tools/torch/build_furnace_chemistry_learner.py "
                   "--campaign <dir> --train " + " ".join(f"{t:g}" for t in args.train),
        "note": ("Learned online by ctx.learnDomains from the furnace chemistry operator's own step odds "
                 "(ctx.react report_hazards); measured:false. The teacher is a trained operator family "
                 "distilled from an illustrative map. Held-out grading: the validation suite's "
                 "glass_chemistry_learner_deploy_held_out_1820k."),
    }
    record_path = args.out.with_name(args.out.stem + ".build_record.json")
    record_path.write_text(json.dumps(record, indent=2) + "\n")
    print(json.dumps({"state": record["state"], "record": str(record_path).replace(root, ""),
                      "domains": record["domains"], "sha256": record["state_sha256"]}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
