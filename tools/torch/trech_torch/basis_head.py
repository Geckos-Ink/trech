"""Basis output head for dense generic surrogates (`generic_surrogate_v2`, `network.basis`).

A basis model splits its inputs in two. The dense network sees only the *network inputs*
and emits coefficient channels; each output is the sum of those coefficients times the raw
values of its *term* inputs, plus an optional bias channel::

    y_o = sum_k c_ok(network inputs) * x[term_ok]  (+ c_o0(network inputs))

The response is therefore exactly linear in every term at any value, so a term outside the
training range is not extrapolated by the network: the engine leaves terms out of its
coverage (out-of-domain, starved and joint) checks. Whether the true response is linear in
the terms is a modelling claim that the model's validation must grade; the head does not
make it true.

The JSON block, nested in the v2 network next to its dense layers::

    "network": {"layers": [...],
                "basis": {"network_inputs": [...], "outputs": [{"terms": [...], "bias": true}],
                          "channel_mean": [...], "channel_std": [...]}}

The last layer emits one standardized value per channel; channel_mean/channel_std
destandardize it into a coefficient. The model's output_mean/output_std stay 0/1 and its
output_transforms identity. The engine reader is `GenericSurrogate::parseBasis`.
"""
from __future__ import annotations

import math
from typing import List, Optional, Sequence, Tuple

import numpy as np


def is_basis_network(network) -> bool:
    return isinstance(network, dict) and isinstance(network.get("basis"), dict)


def channel_plan(basis: dict, inputs: Sequence[str]) -> List[Tuple[List[int], bool]]:
    """Per output: (term input indices, bias flag), in channel order."""
    index = {name: i for i, name in enumerate(inputs)}
    return [([index[name] for name in entry.get("terms") or []], bool(entry.get("bias", False)))
            for entry in basis["outputs"]]


def channel_count(basis: dict) -> int:
    return sum(len(entry.get("terms") or []) + (1 if entry.get("bias") else 0) for entry in basis["outputs"])


def _activate_np(a: np.ndarray, act: str) -> np.ndarray:
    if act == "silu":
        return a / (1.0 + np.exp(-a))
    if act == "relu":
        return np.maximum(a, 0.0)
    if act == "tanh":
        return np.tanh(a)
    if act == "sigmoid":
        return 1.0 / (1.0 + np.exp(-a))
    return a


def predict_basis_np(x: np.ndarray, network: dict, inputs: Sequence[str], xmean, xstd) -> np.ndarray:
    """Float64 NumPy evaluation, the same arithmetic as the engine's predictBasis."""
    basis = network["basis"]
    index = {name: i for i, name in enumerate(inputs)}
    net_idx = [index[name] for name in basis["network_inputs"]]
    xmean = np.asarray(xmean, dtype=float)
    xstd = np.asarray(xstd, dtype=float)
    a = (x[:, net_idx] - xmean[net_idx]) / xstd[net_idx]
    for layer in network["layers"]:
        a = _activate_np(a @ np.array(layer["weights"]).T + np.array(layer["bias"]), layer["activation"])
    coef = a * np.asarray(basis["channel_std"]) + np.asarray(basis["channel_mean"])
    plan = channel_plan(basis, inputs)
    out = np.zeros((len(x), len(plan)))
    channel = 0
    for o, (terms, bias) in enumerate(plan):
        for term in terms:
            out[:, o] += coef[:, channel] * x[:, term]
            channel += 1
        if bias:
            out[:, o] += coef[:, channel]
            channel += 1
    return out


def forward_basis_py(row: Sequence[float], network: dict, inputs: Sequence[str], xm, xs,
                     activate) -> List[float]:
    """Plain-Python evaluation, independent of the NumPy path (validate_model parity)."""
    basis = network["basis"]
    index = {name: i for i, name in enumerate(inputs)}
    a = [(float(row[index[n]]) - xm[index[n]]) / xs[index[n]] for n in basis["network_inputs"]]
    for layer in network["layers"]:
        act = str(layer.get("activation", "none"))
        nxt = []
        for weights, bias in zip(layer["weights"], layer["bias"]):
            total = float(bias)
            for w, v in zip(weights, a):
                total += float(w) * v
            try:
                nxt.append(activate(act, total))
            except OverflowError:
                nxt.append(float("inf"))
        a = nxt
    coef = [v * s + m for v, s, m in zip(a, basis["channel_std"], basis["channel_mean"])]
    out = []
    channel = 0
    for terms, bias in channel_plan(basis, inputs):
        total = 0.0
        for term in terms:
            total += coef[channel] * float(row[term])
            channel += 1
        if bias:
            total += coef[channel]
            channel += 1
        out.append(total)
    return out


def structure_problems(model: dict) -> List[str]:
    """What the engine's parseBasis would refuse, as text (empty when loadable)."""
    network = model.get("network") or {}
    basis = network.get("basis")
    inputs = list(model.get("input_features") or [])
    outputs = list(model.get("output_features") or [])
    problems: List[str] = []
    if model.get("model") != "generic_surrogate_v2":
        return ["network.basis requires generic_surrogate_v2"]
    if not isinstance(basis, dict) or not isinstance(basis.get("network_inputs"), list) or \
            not isinstance(basis.get("outputs"), list) or len(basis["outputs"]) != len(outputs):
        return ["network.basis needs network_inputs and one outputs entry per output feature"]
    net_inputs = basis["network_inputs"]
    if not net_inputs or len(set(net_inputs)) != len(net_inputs) or any(n not in inputs for n in net_inputs):
        problems.append("network_inputs must name distinct input features")
    used = set(net_inputs)
    for entry in basis["outputs"]:
        terms = entry.get("terms") if isinstance(entry, dict) else None
        if not isinstance(terms, list):
            problems.append("outputs entries need a terms array")
            continue
        if any(t not in inputs or t in net_inputs for t in terms) or len(set(terms)) != len(terms):
            problems.append("terms must name distinct input features that are not network inputs")
        if not terms and not entry.get("bias"):
            problems.append("an output needs terms or a bias")
        used.update(terms)
    if set(inputs) - used:
        problems.append("inputs neither network inputs nor terms: " + ", ".join(sorted(set(inputs) - used)))
    if any(t != "identity" for t in model.get("output_transforms") or []):
        problems.append("basis outputs must use the identity transform")
    if any(float(v) != 0.0 for v in model.get("output_mean", [])) or \
            any(float(v) != 1.0 for v in model.get("output_std", [])):
        problems.append("basis models leave output_mean/output_std at 0/1")
    if problems:
        return problems
    channels = channel_count(basis)
    for key in ("channel_mean", "channel_std"):
        values = basis.get(key)
        if not isinstance(values, list) or len(values) != channels or \
                not all(isinstance(v, (int, float)) and math.isfinite(v) for v in values):
            problems.append(f"{key} must hold {channels} finite numbers")
    previous = len(net_inputs)
    for i, layer in enumerate(network.get("layers") or []):
        weights = layer.get("weights") or []
        if any(len(r) != previous for r in weights):
            problems.append(f"layer {i} input width does not chain ({previous} expected)")
        previous = len(weights)
    if not network.get("layers"):
        problems.append("no dense layers")
    elif previous != channels:
        problems.append(f"last layer emits {previous} values for {channels} coefficient channels")
    return problems


def parameter_count(network: dict) -> int:
    return int(sum(len(layer["weights"]) * len(layer["weights"][0]) + len(layer["bias"])
                   for layer in network["layers"]))


def fit_basis(x: np.ndarray, y: np.ndarray, inputs: Sequence[str], terms: Sequence[str], bias: bool,
              widths: Sequence[int], activations: Sequence[str], epochs: int, lr: float, seed: int,
              lr_final_factor: float = 1.0, quiet: bool = False):
    """Fit the coefficient network; returns (network dict, (xmean, xstd), net_inputs).

    The fit runs in float64: a coefficient multiplies a raw term, so its rounding is not
    hidden by output destandardisation as a plain MLP's is. Every output shares the term
    list. Channel scales put each channel's contribution on the output's scale, centred on
    the global least-squares coefficients."""
    import torch

    from . import trace
    from .train_surrogate import _torch_activation

    index = {name: i for i, name in enumerate(inputs)}
    term_idx = [index[t] for t in terms]
    net_idx = [i for i in range(len(inputs)) if i not in term_idx]
    net_inputs = [inputs[i] for i in net_idx]
    xmean = x.mean(axis=0)
    xstd = x.std(axis=0)
    xstd[xstd < 1e-12] = 1.0
    basis_cols = [x[:, term_idx]] + ([np.ones((len(x), 1))] if bias else [])
    design = np.concatenate(basis_cols, axis=1)
    n_out = y.shape[1]
    per_output = design.shape[1]
    means, stds = [], []
    for o in range(n_out):
        coef, *_ = np.linalg.lstsq(design, y[:, o], rcond=None)
        y_std = float(y[:, o].std()) or 1.0
        col_std = design.std(axis=0)
        col_std = np.where(col_std > 0, col_std, 1.0)
        if bias:
            col_std[-1] = 1.0  # the bias column is constant; its channel is scaled like y
        means.extend(float(c) for c in coef)
        stds.extend(float(y_std / s) for s in col_std)
    import os
    torch.manual_seed(seed)
    torch.set_num_threads(max(1, os.cpu_count() or 1))
    torch.set_default_dtype(torch.float64)
    try:
        layers = []
        previous = len(net_idx)
        for width, act in zip(widths, activations):
            layers.extend([torch.nn.Linear(previous, width), _torch_activation(act)])
            previous = width
        layers.append(torch.nn.Linear(previous, per_output * n_out))
        net = torch.nn.Sequential(*layers)
        xs = torch.tensor((x[:, net_idx] - xmean[net_idx]) / xstd[net_idx])
        dt = torch.tensor(design)
        ys_scale = torch.tensor([float(y[:, o].std()) or 1.0 for o in range(n_out)])
        yt = torch.tensor(y)
        cm = torch.tensor(means).reshape(n_out, per_output)
        cs = torch.tensor(stds).reshape(n_out, per_output)
        optim = torch.optim.Adam(net.parameters(), lr=lr)
        with trace.training("basis_head.fit", net, optim, epochs, rows=int(x.shape[0]), seed=seed,
                            loss="mse_standardized", lr_final_factor=lr_final_factor) as progress:
            for epoch in range(epochs):
                if lr_final_factor != 1.0:
                    for group in optim.param_groups:
                        group["lr"] = lr * lr_final_factor ** (epoch / max(1, epochs - 1))
                optim.zero_grad()
                coef = net(xs).reshape(-1, n_out, per_output) * cs + cm
                pred = (coef * dt[:, None, :]).sum(dim=2)
                loss = (((pred - yt) / ys_scale) ** 2).mean()
                loss.backward()
                optim.step()
                if trace.active():
                    progress.epoch(epoch, loss.item())
                if not quiet and (epoch + 1) % max(1, epochs // 10) == 0:
                    print(f"  epoch {epoch + 1}/{epochs}  loss = {loss.item():.3e}")
    finally:
        torch.set_default_dtype(torch.float32)
    from .train_surrogate import _mlp_layers_json
    network = {
        "layers": _mlp_layers_json(net),
        "basis": {
            "network_inputs": net_inputs,
            "outputs": [{"terms": list(terms), "bias": bool(bias)} for _ in range(n_out)],
            "channel_mean": means,
            "channel_std": stds,
        },
    }
    return network, (xmean, xstd), net_inputs


def term_mask(inputs: Sequence[str], network: Optional[dict]) -> Optional[np.ndarray]:
    """Boolean per input: True for a basis term (left out of the coverage checks)."""
    if not is_basis_network(network):
        return None
    terms = {t for entry in network["basis"]["outputs"] for t in entry.get("terms") or []}
    return np.array([name in terms for name in inputs])


def describe(network: dict) -> str:
    widths = [len(layer["weights"]) for layer in network["layers"][:-1]]
    acts = sorted({layer["activation"] for layer in network["layers"][:-1]})
    return f"mlp(hidden={','.join(map(str, widths))},{'/'.join(acts)})+basis({channel_count(network['basis'])})"

