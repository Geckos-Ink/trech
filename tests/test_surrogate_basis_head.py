#!/usr/bin/env python3
"""Basis output head: export schema, numpy/pure-Python parity and exact linearity in its terms."""
from pathlib import Path
import json
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/torch'))
import numpy as np
from distill_discrete_scenario_operators import _make_run
from trech_torch import basis_head
from trech_torch.train_surrogate import input_domain, main, predict_np
from trech_torch.validate_model import check_structure, forward


def law(s, u, v):
    return (1.0 + s * s) * u - 0.5 * s * v + 0.1


def rows(seed, n):
    rng = np.random.default_rng(seed)
    out = []
    for _ in range(n):
        s, u, v = rng.uniform(-1, 1), rng.uniform(-1, 1), rng.uniform(-1, 1)
        out.append({'s': float(s), 'u': float(u), 'v': float(v), 'y': float(law(s, u, v))})
    return out


def test_basis_head():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        _make_run(root / 'train', rows(1, 400), 'sample', 50, 1)
        _make_run(root / 'test', rows(2, 200), 'sample', 50, 2)
        common = ['--runs', str(root / 'train'), '--validation-runs', str(root / 'test'),
                  '--source', 'hook_emits', '--tag', 'sample', '--expand', 'samples',
                  '--inputs', 'u,s,v', '--outputs', 'y', '--hidden', '16', '--epochs', '1500',
                  '--lr', '0.01', '--lr-final-factor', '0.05', '--seed', '7',
                  '--out-json', str(root / 'model.json'), '--manifest', str(root / 'manifest.json')]
        assert main(common + ['--basis-terms', 'u,v', '--basis-bias']) == 0
        model = json.loads((root / 'model.json').read_text())
        manifest = json.loads((root / 'manifest.json').read_text())
        assert model['model'] == 'generic_surrogate_v2' and 'layers' not in model
        assert model['output_transforms'] == ['identity']
        assert model['output_mean'] == [0.0] and model['output_std'] == [1.0]
        basis = model['network']['basis']
        assert basis['network_inputs'] == ['s']
        assert basis['outputs'] == [{'terms': ['u', 'v'], 'bias': True}]
        assert basis_head.structure_problems(model) == []
        assert check_structure(model)['status'] == 'pass'
        assert manifest['structure']['family'] == 'mlp_basis'
        assert manifest['metrics_holdout']['y']['r2'] > 0.999
        # The terms are left out of the joint reference (coordinate 0, as the engine reads them).
        assert model['input_domain']['basis_terms_excluded'] == [0, 2]
        assert all(c[0] == 0.0 and c[2] == 0.0 for c in model['input_domain']['joint']['centers'])
        scalers = [np.asarray(model[k]) for k in ('input_mean', 'input_std', 'output_mean', 'output_std')]
        # Exactly linear in each term at any value: far outside the trained range the
        # prediction is still the coefficient line through the origin plus bias.
        probe = np.array([[0.0, 0.3, 0.0], [1e3, 0.3, 0.0], [0.0, 0.3, -1e3], [2e3, 0.3, 1e3]])
        y = predict_np(probe, model['network'], scalers, ['identity'], model['input_features'])[:, 0]
        bias, cu, cv = y[0], (y[1] - y[0]) / 1e3, (y[2] - y[0]) / -1e3
        np.testing.assert_allclose(y[3], bias + 2e3 * cu + 1e3 * cv, rtol=1e-12)
        np.testing.assert_allclose([cu, cv, bias], [1.09, -0.15, 0.1], atol=0.02)
        # Two independent evaluators agree.
        for row in probe:
            ref = forward(model, row.tolist())[0]
            got = predict_np(row[None, :], model['network'], scalers, ['identity'], model['input_features'])[0, 0]
            assert abs(ref - got) <= 1e-9 * max(1.0, abs(ref))
        # Malformed declarations fail closed, in the trainer and in the structure check.
        for bad in (['--basis-terms', 'u,s,v'], ['--basis-terms', 'w'], ['--basis-bias'],
                    ['--basis-terms', 'u', '--linear']):
            try:
                main(common + bad)
            except SystemExit:
                pass
            else:
                raise AssertionError(f'accepted {bad}')
        broken = json.loads(json.dumps(model))
        broken['network']['basis']['outputs'][0]['terms'] = ['u', 's']
        assert basis_head.structure_problems(broken)
        broken = json.loads(json.dumps(model))
        broken['output_std'] = [2.0]
        assert basis_head.structure_problems(broken)
        # Without a term mask the joint reference keeps every coordinate.
        x = np.array([[1.0, 2.0], [3.0, 5.0], [0.0, 1.0]])
        plain = input_domain(x, (x.mean(0), x.std(0), None, None), joint_centers=3)
        assert 'basis_terms_excluded' not in plain


if __name__ == '__main__':
    test_basis_head()
    print('surrogate basis head: PASS')
