module

public import Trech.Methods.Decay
public import Mathlib.Analysis.SpecialFunctions.Log.Basic
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum

/-!
# The arbiter's policy gate

Role: `method_property`. `MethodArbiter` (`src/ml/MethodArbiter.cpp`) selects per element with
its learned policy (the method with the lowest predicted error, `Trech.Methods.Hysteresis`) only
while that policy beats the recent leader on two decayed scores, both kept by the update
`s ← λ s + x` of `Trech.Methods.Decay`, both graded on every call whichever policy ran:

* the **log-ratio score** `S`, whose call contribution is
  `log ((leaderSq + tiny) / (learnedSq + tiny))`, the log of the leader's summed squared error
  over the learned policy's on that call (`tiny` the error floor's rows);
* the **totals** `L` and `R`, the decayed summed squared errors of the leader's and the learned
  policy's selections.

The gate (`arbiterAppliesLearnedPolicy`, `include/trech/ml/MethodArbiter.hpp`) is open when
`0 < S` and `R ≤ L` (and once enough calls have distinguished the methods). These theorems say
what it bounds and why it needs both scores:

* `excess_step_of_open`, `excess_le_last_call`: while the totals let the policy run (`R ≤ L`),
  the call it runs on can leave the learned total above the leader's by at most that call's own
  excess `learnedSq − leaderSq` (for `λ ≥ 0`): earlier calls never add to it. The next call is
  gated on the new totals, so a learned policy that keeps losing is shut off by its first loss
  that the decayed evidence cannot absorb; losses never compound behind an open gate.
* `score_ge_last_call`, `score_gt_last_call`: likewise for the log-ratio score: after a call
  run with `0 < S` the score is at least that call's ratio (strictly above it when `λ > 0`).
* `score_alone_admits_worse_total`: the log-ratio score alone is not enough. Two calls where the
  learned policy wins by 4× and loses by 3× have a positive score while its total squared error
  is 3.25 against 2: many small relative wins hide a large absolute loss.
* `total_alone_admits_worse_score`: nor are the totals alone. One large win (4 against 1) and
  three losses by 2× keep the learned total at 7 against 7 while the score is `−log 2`.

Classic implementation (the running path): `arbiterAppliesLearnedPolicy` and the score updates
in `src/ml/MethodArbiter.cpp` (`decayedUpdate`), compiled without floating-point contraction.

Conformance: `tests/test_formal_laws.cpp` (`policyGatePairs`) checks the rule against `Open` on
random inputs with NaNs; on an arbiter whose methods swap accuracy halfway, it checks on every
call that the learned policy ran exactly when `Open` held for the exported state, that each
total advances by `λ D + d` and that the excess after a call run open stays within the call's
own excess, and that the score after such a call is at least its ratio.

Mathlib has no gated-policy statement; the proofs use `mul_le_mul_of_nonneg_left`,
`Real.log_lt_log`, `Real.log_inv` and `Real.log_pow`.
-/

@[expose] public section

namespace Trech.Methods.PolicyGate

open Trech.Methods.Decay

/-- One call's contribution to the log-ratio score: leader over learned, floor-shifted. -/
noncomputable def logRatio (tiny leaderSq learnedSq : ℝ) : ℝ :=
  Real.log ((leaderSq + tiny) / (learnedSq + tiny))

/-- The gate on the decayed scores: the log-ratio score is positive and the learned policy's
decayed total is no larger than the leader's. -/
def Open (score leaderTotal learnedTotal : ℝ) : Prop :=
  0 < score ∧ learnedTotal ≤ leaderTotal

/-- One update of both totals after a call run with `R ≤ L`: the learned excess is at most the
call's own excess. -/
theorem excess_step_of_open {lam : ℝ} (hlam : 0 ≤ lam) {L R leaderSq learnedSq : ℝ}
    (h : R ≤ L) :
    decayStep lam R learnedSq - decayStep lam L leaderSq ≤ learnedSq - leaderSq := by
  unfold decayStep
  have := mul_le_mul_of_nonneg_left h hlam
  linarith

/-- Over whole runs: when the totals after `T` calls let the learned policy run, the totals after
the next call differ by at most that call's excess. -/
theorem excess_le_last_call {lam : ℝ} (hlam : 0 ≤ lam) (leaderSq learnedSq : ℕ → ℝ) (T : ℕ)
    (h : decayed lam learnedSq T ≤ decayed lam leaderSq T) :
    decayed lam learnedSq (T + 1) - decayed lam leaderSq (T + 1) ≤ learnedSq T - leaderSq T := by
  simp only [decayed]
  exact excess_step_of_open hlam h

/-- The gate's totals condition is the one `excess_le_last_call` needs. -/
theorem excess_le_last_call_of_open {lam : ℝ} (hlam : 0 ≤ lam) (leaderSq learnedSq : ℕ → ℝ)
    (score : ℝ) (T : ℕ) (h : Open score (decayed lam leaderSq T) (decayed lam learnedSq T)) :
    decayed lam learnedSq (T + 1) - decayed lam leaderSq (T + 1) ≤ learnedSq T - leaderSq T :=
  excess_le_last_call hlam leaderSq learnedSq T h.2

/-- After a call run with a positive log-ratio score, the score is at least that call's ratio. -/
theorem score_ge_last_call {lam S r : ℝ} (hlam : 0 ≤ lam) (h : 0 < S) : r ≤ decayStep lam S r := by
  unfold decayStep
  have := mul_nonneg hlam h.le
  linarith

/-- Strictly above it when the score remembers (`λ > 0`). -/
theorem score_gt_last_call {lam S r : ℝ} (hlam : 0 < lam) (h : 0 < S) : r < decayStep lam S r := by
  unfold decayStep
  have := mul_pos hlam h
  linarith

/-- The score alone admits a worse total (`λ = 1`, `tiny = 0`): wins by 4× (leader 1, learned
1/4) and losses by 3× (leader 1, learned 3) give a positive score, `log 4 − log 3`, while the
learned total 13/4 exceeds the leader's 2. -/
theorem score_alone_admits_worse_total :
    0 < logRatio 0 1 (1 / 4) + logRatio 0 1 3 ∧ (1 : ℝ) + 1 < 1 / 4 + 3 := by
  refine ⟨?_, by norm_num⟩
  have h4 : logRatio 0 1 (1 / 4) = Real.log 4 := by
    unfold logRatio; norm_num
  have h3 : logRatio 0 1 3 = -Real.log 3 := by
    unfold logRatio
    rw [show ((1 : ℝ) + 0) / (3 + 0) = (3 : ℝ)⁻¹ by norm_num, Real.log_inv]
  rw [h4, h3]
  have := Real.log_lt_log (by norm_num : (0 : ℝ) < 3) (by norm_num : (3 : ℝ) < 4)
  linarith

/-- The totals alone admit a worse score (`λ = 1`, `tiny = 0`): one win 4 against 1 and three
losses 1 against 2 tie the totals at 7 while the score is `log 4 − 3 log 2 = −log 2 < 0`. -/
theorem total_alone_admits_worse_score :
    logRatio 0 4 1 + 3 * logRatio 0 1 2 < 0 ∧ (1 : ℝ) + 3 * 2 ≤ 4 + 3 * 1 := by
  refine ⟨?_, by norm_num⟩
  have h4 : logRatio 0 4 1 = 2 * Real.log 2 := by
    unfold logRatio
    rw [show ((4 : ℝ) + 0) / (1 + 0) = 2 ^ 2 by norm_num, Real.log_pow]
    norm_num
  have h2 : logRatio 0 1 2 = -Real.log 2 := by
    unfold logRatio
    rw [show ((1 : ℝ) + 0) / (2 + 0) = (2 : ℝ)⁻¹ by norm_num, Real.log_inv]
  rw [h4, h2]
  have := Real.log_pos (by norm_num : (1 : ℝ) < 2)
  linarith

end Trech.Methods.PolicyGate
