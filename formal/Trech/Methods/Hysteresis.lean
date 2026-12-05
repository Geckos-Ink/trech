module

public import Mathlib.Analysis.Real.Sqrt
public import Mathlib.Analysis.SpecialFunctions.Log.Basic
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum
import Mathlib.Tactic.FinCases

/-!
# The learned policy's hysteresis

Role: `method_property`. Under its learned policy `MethodArbiter` (`src/ml/MethodArbiter.cpp`)
predicts each method's log error per element, finds the candidate `a` with the lowest, and
compares it with the recent leader `l`. It leaves the leader only when the predicted advantage
exceeds a margin set by evidence, the two error learners' own prequential log-RMSE combined:

  `select = a`  when  `p a + μ < p l`,  `μ = √(v a + v l)`,  else `select = l`

(`p` the predicted log error, `v` the variance of each predicted mean in log units: the squared
standard error of the error law that predicted it, `σ² p / n_eff` for a fit with `p` basis terms
over `n_eff` effective rows). These
theorems say what that rule guarantees and what it costs; they name no method or material.

* `select_eq_or`: it selects the best candidate or the leader, nothing else.
* `select_le_leader`: it never selects a method predicted worse than the leader, whatever the
  margin.
* `advantage_of_leave`, `leave_strictly_better`: when it leaves the leader, the predicted
  advantage exceeds the margin, so with a nonnegative margin the new method is predicted strictly
  better.
* `select_zero_margin`: a zero margin reduces the rule to the lowest predicted error.
  `margin_eq_zero_iff`: the margin is zero exactly when both learners have zero variance.
* `regret_le_margin`: the price of hysteresis: the selected method's predicted log error exceeds
  the lowest by at most the margin. `keeps_worse`: that price is real: a positive margin can keep
  a leader predicted worse.
* `leaves_antitone`, `stays_of_large_margin`: a larger margin never leaves where a smaller one
  stays, and a margin at least the advantage keeps the leader. `margin_mono`, `margin_ge_left`,
  `margin_ge_right`: the margin grows with either learner's variance and is at least each one's
  RMSE, so a less certain learner moves the selection less.
* `best_log`: the engine finds `a` on raw predicted errors and compares in log units; the log of
  `error + floor` keeps the best candidate the best.

The theorems hold for any margin, so they did not change when the engine replaced its margin
(2026-12-05): it had used each learner's prequential variance over single rows, the spread of
single-element errors rather than the uncertainty of a mean, which kept most cells on a leader
predicted worse. Where a law's standard error is unknown (a state saved without its effective
rows) the engine still uses that variance.

Scope: the engine treats an ungraded learner's variance as infinite, which keeps the leader (an
infinite margin), and a NaN comparison as no advantage; real numbers have neither, so the
conformance checks test both. When the leader has no predicted error the engine applies no
hysteresis. Ties for the best go to the first method in declared order; the theorems hold for
any best candidate.

Classic implementation (the running path): `arbiterLeavesLeader` (declared in
`include/trech/ml/MethodArbiter.hpp`) in `src/ml/MethodArbiter.cpp`,
called per element by `MethodArbiter::step`, which reports the variances it used
(`MethodArbiterResult::errorVariance`).

Conformance: `tests/test_formal_laws.cpp` (`hysteresisPairs`) checks `arbiterLeavesLeader` against
`select` on random inputs (with zero, infinite and NaN variances), and drives an arbiter whose
methods win in different domains: on every element of a learned-policy call the selection must
equal `select` recomputed from the reported predicted errors and variances, never be predicted
worse than the leader, and leave the leader only with an advantage above the margin.
-/

@[expose] public section

namespace Trech.Methods.Hysteresis

variable {ι : Type*}

/-- `a` has the lowest predicted log error. -/
def IsBest (p : ι → ℝ) (a : ι) : Prop := ∀ j, p a ≤ p j

/-- The learned policy's choice for one element: the best candidate `a` when its predicted
advantage over the leader `l` exceeds the margin `μ`, else the leader. -/
noncomputable def select (p : ι → ℝ) (a l : ι) (μ : ℝ) : ι :=
  if p a + μ < p l then a else l

/-- The margin from the two error learners' variances (log units). -/
noncomputable def margin (va vl : ℝ) : ℝ := Real.sqrt (va + vl)

theorem select_eq_or (p : ι → ℝ) (a l : ι) (μ : ℝ) : select p a l μ = a ∨ select p a l μ = l := by
  unfold select; split_ifs
  · exact Or.inl rfl
  · exact Or.inr rfl

theorem select_le_leader (p : ι → ℝ) (a l : ι) (μ : ℝ) (ha : IsBest p a) :
    p (select p a l μ) ≤ p l := by
  unfold select; split_ifs
  · exact ha l
  · exact le_rfl

theorem advantage_of_leave (p : ι → ℝ) (a l : ι) (μ : ℝ) (h : select p a l μ ≠ l) :
    μ < p l - p (select p a l μ) := by
  unfold select at *
  split_ifs at h ⊢ with hc
  · linarith
  · exact absurd rfl h

theorem leave_strictly_better (p : ι → ℝ) (a l : ι) (μ : ℝ) (hμ : 0 ≤ μ) (h : select p a l μ ≠ l) :
    p (select p a l μ) < p l := by
  have := advantage_of_leave p a l μ h
  linarith

theorem select_zero_margin (p : ι → ℝ) (a l : ι) (ha : IsBest p a) : IsBest p (select p a l 0) := by
  unfold select; split_ifs with hc
  · exact ha
  · intro j
    have : p l ≤ p a := by linarith [not_lt.mp hc]
    linarith [ha j]

theorem regret_le_margin (p : ι → ℝ) (a l : ι) (μ : ℝ) (hμ : 0 ≤ μ) :
    p (select p a l μ) - p a ≤ μ := by
  unfold select; split_ifs with hc
  · linarith
  · linarith [not_lt.mp hc]

theorem keeps_worse :
    ∃ (p : Fin 2 → ℝ) (μ : ℝ), 0 < μ ∧ IsBest p 0 ∧ select p 0 1 μ = 1 ∧ p 0 < p 1 := by
  refine ⟨![0, 1 / 2], 1, by norm_num, ?_, ?_, by norm_num⟩
  · intro j; fin_cases j <;> norm_num
  · unfold select; rw [ite_eq_right (by norm_num)]

theorem leaves_antitone (p : ι → ℝ) (a l : ι) {μ μ' : ℝ} (hμ : μ ≤ μ') (hal : a ≠ l)
    (h : select p a l μ' = a) : select p a l μ = a := by
  unfold select at *
  split_ifs at h with hc
  · rw [ite_eq_left (by linarith)]
  · exact absurd h.symm hal

theorem stays_of_large_margin (p : ι → ℝ) (a l : ι) (μ : ℝ) (h : p l - p a ≤ μ) :
    select p a l μ = l := by
  unfold select; rw [ite_eq_right (by linarith)]

theorem margin_nonneg (va vl : ℝ) : 0 ≤ margin va vl := Real.sqrt_nonneg _

theorem margin_mono {va vl va' vl' : ℝ} (ha : va ≤ va') (hl : vl ≤ vl') :
    margin va vl ≤ margin va' vl' := Real.sqrt_le_sqrt (by linarith)

theorem margin_ge_left (va vl : ℝ) (hvl : 0 ≤ vl) : Real.sqrt va ≤ margin va vl :=
  Real.sqrt_le_sqrt (by linarith)

theorem margin_ge_right (va vl : ℝ) (hva : 0 ≤ va) : Real.sqrt vl ≤ margin va vl :=
  Real.sqrt_le_sqrt (by linarith)

theorem margin_eq_zero_iff (va vl : ℝ) (hva : 0 ≤ va) (hvl : 0 ≤ vl) :
    margin va vl = 0 ↔ va = 0 ∧ vl = 0 := by
  unfold margin
  rw [Real.sqrt_eq_zero']
  constructor
  · intro h; constructor <;> linarith
  · rintro ⟨rfl, rfl⟩; norm_num

theorem best_log (err : ι → ℝ) (a : ι) (f : ℝ) (hf : 0 < f) (he : ∀ j, 0 ≤ err j)
    (ha : ∀ j, err a ≤ err j) : IsBest (fun j => Real.log (err j + f)) a :=
  fun j => Real.log_le_log (by linarith [he a]) (by linarith [ha j])

end Trech.Methods.Hysteresis
