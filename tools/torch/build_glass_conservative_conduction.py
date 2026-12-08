"""Build the glass_from_sand conservative set conduction operator (one antisymmetric pair message).

The set-network conduction (`build_glass_conduction_set_models.py`) learns each cell's rate from
its face-neighbour SET with one DeepSets model per cell material. Its pooled readout is per cell,
so the heat it moves out of a cell is not the heat its neighbour receives (0.29% of the heat moved
leaks). This builder learns the same rates as a DeepSets whose readout is the identity:

    rate_i = sum over face neighbours j of  m(x_i, x_j),     m(a, b) = g(a, b) - g(b, a)

`m` is the per-pair message: antisymmetric by construction, so the sum pooling can be done by
`ctx.interact`, which applies one double to both members (equal and opposite) and keeps the total
heat exactly. `g` is an MLP over the two members' (temperature, one-hot material) features; the
export doubles its layers into one plain MLP (`generic_surrogate_v1`) that computes g(a,b) and
g(b,a) side by side and subtracts them, so the engine needs no new code to run it.

Training data: the per-cell rows the existing set builder records (`conduction_set_sample_<kind>`,
the rate the PAIR operator applied to each sampled cell). The message is never shown a per-pair
target; it is fitted only through the sum over each cell's neighbours. The per-pair teacher maps
(`data/glass_furnace_operators/conduction_*.json`) are read only to grade the learned message on
held-out runs, pair by pair.

    PYTHONPATH=tools/torch build/render-venv/bin/python tools/torch/build_glass_conservative_conduction.py

Runs: the same recorded whole-run splits as the set builder (it is imported); missing engine runs
are executed with `--binary`. measured:false distillation of an illustrative teacher: it shows a
conservative set operator driving a scenario, not glass metrology.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_glass_conduction_set_models as setbuild  # noqa: E402
from trech_torch import train_surrogate as ts  # noqa: E402

OUT_DIR = setbuild.OUT_DIR
OUT_JSON = f"{OUT_DIR}/conduction_pair_message.json"
TEACHER_DIR = "data/glass_furnace_operators"
KINDS = setbuild.KINDS
MEMBER = ("temperature_k", "is_batch_solid", "is_melt", "is_glass")
INPUTS = [f"a_{f}" for f in MEMBER] + [f"b_{f}" for f in MEMBER]
NETWORK = {"widths": [32, 32], "activation": "silu", "epochs": 1500, "lr": 0.01,
           "lr_final_factor": 0.05, "seed": 20261208}


def load_cells(run_dir: Path, kind: str) -> list:
    """Per-cell rows of one run and cell material: (own features, neighbour list, rate)."""
    tag = f"conduction_set_sample_{kind}"
    cells = []
    with (run_dir / "trech_hook_emits.jsonl").open() as fh:
        for line in fh:
            if tag not in line:
                continue
            rec = json.loads(line)
            if rec.get("tag") != tag:
                continue
            for row in rec.get("payload", {}).get("samples", []):
                own_t = float(row["temperature_k"])
                own = [own_t] + [1.0 if kind == k else 0.0 for k in KINDS]
                neighbours = []
                for s in range(setbuild.SLOTS):
                    if row.get(f"nb{s}_present", 0.0) < 0.5:
                        continue
                    neighbours.append([own_t + float(row[f"nb{s}_delta_temperature_k"])] +
                                      [float(row[f"nb{s}_is_{k}"]) for k in KINDS])
                cells.append((own, neighbours, float(row["d_temperature_k_dt"])))
    return cells


def split_rows(work: Path, names: list) -> tuple:
    """Flatten cells into pair rows: A/B members, the owning cell of every pair, the cell rate,
    and the run index of every cell (for run-grouped calibration)."""
    a, b, owner, rate, run_of = [], [], [], [], []
    for r, name in enumerate(names):
        for kind in KINDS:
            for own, neighbours, y in load_cells(work / name, kind):
                cell = len(rate)
                rate.append(y)
                run_of.append(r)
                for nb in neighbours:
                    a.append(own)
                    b.append(nb)
                    owner.append(cell)
    return (np.asarray(a, float), np.asarray(b, float), np.asarray(owner, int),
            np.asarray(rate, float), np.asarray(run_of, int))


def teacher_message(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    """The teacher's per-pair rate on member A (its declared per-material-pair map)."""
    out = np.zeros(len(a))
    kind_a = np.argmax(a[:, 1:], axis=1)
    kind_b = np.argmax(b[:, 1:], axis=1)
    for i in range(len(KINDS)):
        for j in range(len(KINDS)):
            mask = (kind_a == i) & (kind_b == j)
            if not mask.any():
                continue
            name = "__".join(sorted((KINDS[i], KINDS[j])))
            model = json.loads(Path(TEACHER_DIR, f"conduction_{name}.json").read_text())
            mean, std = np.asarray(model["input_mean"]), np.asarray(model["input_std"])
            w = np.asarray(model["layers"][0]["weights"])[0]
            bias = model["layers"][0]["bias"][0]
            x = np.stack([a[mask, 0], b[mask, 0]], axis=1)
            out[mask] = ((x - mean) / std) @ w + bias
    return out


def fit(train, valid, scale):
    import torch

    torch.manual_seed(NETWORK["seed"])
    xmean, xstd, ystd = scale
    widths = NETWORK["widths"]
    layers, width = [], 2 * len(MEMBER)
    for w in widths:
        layers += [torch.nn.Linear(width, w), torch.nn.SiLU()]
        width = w
    layers.append(torch.nn.Linear(width, 1))
    g = torch.nn.Sequential(*layers).double()

    def tensors(split):
        a, b, owner, rate, _run = split
        za = torch.tensor((a - xmean) / xstd)
        zb = torch.tensor((b - xmean) / xstd)
        return (torch.cat([za, zb], 1), torch.cat([zb, za], 1), torch.tensor(owner),
                torch.tensor(rate / ystd), len(rate))

    def predict(t):
        ab, ba, owner, _y, n = t
        message = (g(ab) - g(ba))[:, 0]
        return torch.zeros(n, dtype=message.dtype).index_add(0, owner, message)

    tr, va = tensors(train), tensors(valid)
    opt = torch.optim.Adam(g.parameters(), lr=NETWORK["lr"])
    sched = torch.optim.lr_scheduler.ExponentialLR(
        opt, gamma=NETWORK["lr_final_factor"] ** (1.0 / NETWORK["epochs"]))
    best, best_state = float("inf"), None
    for _epoch in range(NETWORK["epochs"]):
        opt.zero_grad()
        loss = torch.mean((predict(tr) - tr[3]) ** 2)
        loss.backward()
        opt.step()
        sched.step()
        with torch.no_grad():
            v = float(torch.mean((predict(va) - va[3]) ** 2))
        if v < best:
            best, best_state = v, {k: t.clone() for k, t in g.state_dict().items()}
    g.load_state_dict(best_state)
    return g, best


def antisymmetric_layers(g, n_member: int) -> list:
    """Export m(a,b) = g(a,b) - g(b,a) as one MLP: the first layer stacks g's weights on the
    inputs as given and on the inputs with the members swapped; hidden layers are block
    diagonal; the last layer subtracts the second copy. The bias of the output cancels, so the
    exported network is antisymmetric to the last bit whatever g learned."""
    layers = ts._mlp_layers_json(g)
    out = []
    for idx, layer in enumerate(layers):
        w = np.asarray(layer["weights"], float)
        bias = np.asarray(layer["bias"], float)
        if idx == 0:
            swapped = np.concatenate([w[:, n_member:], w[:, :n_member]], axis=1)
            w2, b2 = np.concatenate([w, swapped], 0), np.concatenate([bias, bias])
        elif idx < len(layers) - 1:
            z = np.zeros_like(w)
            w2 = np.block([[w, z], [z, w]])
            b2 = np.concatenate([bias, bias])
        else:
            w2, b2 = np.concatenate([w, -w], axis=1), bias - bias
        out.append({"weights": w2.tolist(), "bias": b2.tolist(), "activation": layer["activation"]})
    return out


def forward(layers: list, x: np.ndarray) -> np.ndarray:
    h = x
    for layer in layers:
        h = h @ np.asarray(layer["weights"]).T + np.asarray(layer["bias"])
        if layer["activation"] == "silu":
            h = h / (1.0 + np.exp(-h))
    return h[:, 0]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--binary", default="build/rel/trech")
    ap.add_argument("--work", default="build/glass_conduction_set")
    args = ap.parse_args(argv)
    work = Path(args.work)
    record = {"schema": "trech_model_build_record_v1",
              "builder": "tools/torch/build_glass_conservative_conduction.py",
              "scenario": setbuild.SCENARIO, "base_params": setbuild.BASE_PARAMS,
              "runs": {}, "engine_commands": [], "network": NETWORK,
              "env": {"PYTHONPATH": "tools/torch"}, "cwd": "repository root"}
    for split, runs in setbuild.RUNS.items():
        record["runs"][split] = [{"name": n, "seed": s, "params": p} for n, s, p in runs]
        for name, seed, params in runs:
            cmd = setbuild.engine_command(args.binary, work / name, seed, params)
            record["engine_commands"].append(" ".join(cmd))
            if (work / name / "trech_hook_emits.jsonl").exists():
                continue
            print("engine:", name, flush=True)
            (work).mkdir(parents=True, exist_ok=True)
            with (work / f"{name}.log").open("w") as log:
                subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, check=True)

    names = {split: [n for n, _s, _p in runs] for split, runs in setbuild.RUNS.items()}
    data = {split: split_rows(work, names[split]) for split in names}
    a_tr, b_tr = data["train"][0], data["train"][1]
    members = np.concatenate([a_tr, b_tr], 0)
    # One scaler for both members: swapping members in standardized space is then swapping them
    # in raw units, which the doubled export relies on.
    xmean, xstd = members.mean(0), members.std(0)
    xstd[xstd < 1e-12] = 1.0
    ystd = float(np.std(data["train"][3])) or 1.0
    g, best = fit(data["train"], data["validation"], (xmean, xstd, ystd))
    layers = antisymmetric_layers(g, len(MEMBER))
    full_mean, full_std = np.concatenate([xmean, xmean]), np.concatenate([xstd, xstd])

    def message(a, b):
        return forward(layers, (np.concatenate([a, b], 1) - full_mean) / full_std) * ystd

    report = {}
    for split in ("validation", "calibration", "test"):
        a, b, owner, rate, _run = data[split]
        m = message(a, b)
        cell = np.bincount(owner, weights=m, minlength=len(rate))
        teacher = teacher_message(a, b)
        report[split] = {
            "cell": ts.evaluate(rate[:, None], cell[:, None], ["d_temperature_k_dt"])["d_temperature_k_dt"],
            "pair_vs_teacher": ts.evaluate(teacher[:, None], m[:, None], ["d_temperature_k_dt"])["d_temperature_k_dt"],
            "cells": int(len(rate)), "pairs": int(len(a)),
            "antisymmetry_max_abs": float(np.max(np.abs(m + message(b, a)))) if len(a) else 0.0,
        }
    a, b, _o, _r, run_of_cell = data["calibration"]
    pair_run = run_of_cell[data["calibration"][2]]
    interval = ts.calibration_interval(teacher_message(a, b)[:, None], message(a, b)[:, None],
                                       ["d_temperature_k_dt"], 0.9,
                                       [f"{args.work}/{n}" for n in names["calibration"]], groups=pair_run)
    interval["target"] = "per-pair message against the teacher's pair map on calibration runs"
    pairs_train = np.concatenate([np.concatenate([a_tr, b_tr], 1), np.concatenate([b_tr, a_tr], 1)], 0)
    domain = ts.input_domain(pairs_train, (full_mean, full_std, None, None))
    test = report["test"]
    holdout = ts.holdout_block({"d_temperature_k_dt": test["pair_vs_teacher"]}, test["pairs"])
    holdout["per_cell"] = test["cell"]
    meta = {"runs": [f"{args.work}/{n}" for n in names["train"]],
            "validation_runs": [f"{args.work}/{n}" for n in names["validation"]],
            "source": "hook_emits", "tag": "conduction_set_sample_<kind>",
            "model_kind": "antisymmetric pair message m(a,b)=g(a,b)-g(b,a), g=mlp(32-32,silu), "
                          "fitted through the sum over each cell's face neighbours",
            "seed": NETWORK["seed"], "best_validation_loss": best}
    note = {"description": ("Per-pair conduction message of the conservative set operator: rate on member a "
                            "from the two members' temperature and material; antisymmetric by construction "
                            "and applied equal-and-opposite by ctx.interact, so it moves heat without "
                            "creating any. Fitted only through each cell's summed neighbour messages; "
                            "graded pair by pair against the illustrative pair maps on held-out runs."),
            "teacher": "glass_from_sand pair conduction operator (data/glass_furnace_operators/conduction_*)",
            "measured": False, "operator_role": "cell_conduction_message", "report": report}
    ts.write_generic_json(Path(OUT_JSON), INPUTS, ["d_temperature_k_dt"],
                          (full_mean, full_std, np.zeros(1), np.asarray([ystd])), layers, meta,
                          domain=domain, scale_bands=["meso"], holdout=holdout, note=note,
                          interval=interval)
    record["report"] = report
    Path(OUT_DIR, "conservative_build_record.json").write_text(json.dumps(record, indent=1) + "\n",
                                                                 encoding="utf-8")
    print(json.dumps(report, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
