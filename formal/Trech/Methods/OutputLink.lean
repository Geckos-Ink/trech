module

public import Mathlib.Analysis.SpecialFunctions.Sigmoid
public import Mathlib.Analysis.SpecialFunctions.Log.Basic

/-!
# Output transforms of learned models (`exp`, `sigmoid`)

Role: `method_property`. A `generic_surrogate_v2`/`v3` model declares one `output_transforms`
entry per output. `GenericSurrogate::predictInto` in `src/ml/GenericSurrogate.cpp` destandardises
the network output to an encoded value `v`, then publishes `exp v` for an `exp` output and, for
a `sigmoid` output, the overflow-safe form: with `d = exp (-|v|)`, `1 / (1 + d)` when `v ≥ 0`
and `d / (1 + d)` otherwise. The trainer (`tools/torch/trech_torch/train_surrogate.py`) fits an
`exp` output on `log y` and a `sigmoid` output on `log p - log1p (-p)`.

* `exp_output_pos`: an `exp` output is positive.
* `stableSigmoid_eq`: both branches of the engine's form equal Mathlib's `Real.sigmoid`, so a
  `sigmoid` output lies in `(0, 1)` (`stableSigmoid_mem`, from `Real.sigmoid_pos` and
  `Real.sigmoid_lt_one`) and increases with `v` (`stableSigmoid_strictMono`).
* `decay_le_one`: the only exponential the engine evaluates there has a non-positive argument,
  so it never overflows; an infinite encoded value is refused before the transform.
* `exp_log_roundtrip`, `sigmoid_logit_roundtrip`: decoding the trainer's encoding of a label
  returns the label (`y > 0`; `0 < p < 1`), so a model that fitted its encoded labels exactly
  reproduces them.

Over the reals. In doubles `exp` underflows to 0 below about −745 and the sigmoid rounds to 0 or
1 for `|v|` above about 37; conformance states where the strict bounds hold.
-/

@[expose] public section

open Real

namespace Trech.Methods.OutputLink

/-- The engine's overflow-safe sigmoid. -/
noncomputable def stableSigmoid (v : ℝ) : ℝ :=
  if 0 ≤ v then 1 / (1 + exp (-|v|)) else exp (-|v|) / (1 + exp (-|v|))

theorem exp_output_pos (v : ℝ) : 0 < exp v := exp_pos v

theorem decay_le_one (v : ℝ) : exp (-|v|) ≤ 1 :=
  exp_le_one_iff.mpr (neg_nonpos.mpr (abs_nonneg v))

theorem stableSigmoid_eq (v : ℝ) : stableSigmoid v = sigmoid v := by
  unfold stableSigmoid
  rw [sigmoid_def]
  split_ifs with h
  · rw [abs_of_nonneg h, one_div]
  · have hv : v < 0 := lt_of_not_ge h
    rw [abs_of_neg hv, neg_neg]
    have h1 : (0 : ℝ) < 1 + exp v := by positivity
    have h2 : (0 : ℝ) < 1 + exp (-v) := by positivity
    rw [div_eq_iff h1.ne', inv_mul_eq_div, eq_div_iff h2.ne', mul_add, mul_one,
      ← exp_add, add_neg_cancel, exp_zero, add_comm]

theorem stableSigmoid_mem (v : ℝ) : 0 < stableSigmoid v ∧ stableSigmoid v < 1 := by
  rw [stableSigmoid_eq]
  exact ⟨sigmoid_pos v, sigmoid_lt_one v⟩

theorem stableSigmoid_strictMono : StrictMono stableSigmoid := by
  intro a b hab
  rw [stableSigmoid_eq, stableSigmoid_eq]
  exact sigmoid_strictMono hab

theorem exp_log_roundtrip {y : ℝ} (hy : 0 < y) : exp (log y) = y := exp_log hy

theorem sigmoid_logit_roundtrip {p : ℝ} (h0 : 0 < p) (h1 : p < 1) :
    stableSigmoid (log p - log (1 - p)) = p := by
  have hq : 0 < 1 - p := by linarith
  rw [stableSigmoid_eq, sigmoid_def, neg_sub, exp_sub, exp_log hq, exp_log h0]
  field_simp
  ring

end Trech.Methods.OutputLink
