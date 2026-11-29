module

public import Mathlib.Data.Fintype.Card
public import Mathlib.Basic.Real.Basic

/-!
# The `withhold_extrapolated` trust gate of `ctx.learnDomains`

Role: `method_property`. A caller that applies the domain learner's predictions (closed-loop
deployment) passes `withhold_extrapolated: true`. After the learner's update,
`withholdExtrapolated` in `src/ml/DomainLearner.cpp` replaces every target's prediction and
standard deviation of each row the learner flagged as extrapolating (outside its domain's
envelope or joint support) by NaN, and returns how many rows it withheld. The caller keeps its
own law wherever no prediction is published.

Rows are `Fin n`, targets `Fin t`; a published value is `Option ℝ` (`none` is the engine's NaN).

* `withhold_flagged`, `withhold_unflagged`: a flagged row publishes nothing for any target; an
  unflagged row publishes exactly what the learner predicted.
* `withhold_idem`: withholding twice is withholding once.
* `deploy_flagged`, `deploy_unflagged`: the applied value is the caller's own law on a flagged
  row and the learner's prediction on an unflagged row that has one.
* `withheld_le_absent`, `absent_eq_withheld`: the withheld count is at most the number of rows
  without a published value, with equality exactly when every unflagged row has a prediction.
* `absent_ne_withheld_example`: the hypothesis is needed. A row the learner has no model for
  yet publishes NaN without being flagged, so `withheld` is not the count of NaN rows.

The gate acts on the published result only: the learner's update has already run, so its
routing, grading and state do not depend on the flag. That is a fact about the call order in
`src/js/JsRuntime.cpp`, checked on the engine, not a statement here.

Classic implementation (the running path): `src/ml/DomainLearner.cpp` (`withholdExtrapolated`).

Conformance: `tests/test_formal_laws.cpp` (`withholdPairs`) runs two learners on the same
drifting batches, withholds on one, and compares rows, counts and exported state.
-/

@[expose] public section

namespace Trech.Methods.Withhold

variable {n t : ℕ}

/-- Published predictions: row `i`, target `k`; `none` is the engine's NaN. -/
abbrev Published (n t : ℕ) := Fin n → Fin t → Option ℝ

/-- The gate: a flagged row publishes nothing. -/
def withhold (flag : Fin n → Bool) (p : Published n t) : Published n t :=
  fun i k => if flag i then none else p i k

/-- Rows withheld: the flagged rows (`withheldCount`). -/
def withheld (flag : Fin n → Bool) : ℕ :=
  (Finset.univ.filter fun i => flag i = true).card

/-- Rows that publish no value for target `k`. -/
def absent (q : Published n t) (k : Fin t) : ℕ :=
  (Finset.univ.filter fun i => (q i k).isNone = true).card

/-- What the caller applies: the published prediction, else its own law. -/
def deploy (flag : Fin n → Bool) (p : Published n t) (own : Fin n → Fin t → ℝ) :
    Fin n → Fin t → ℝ :=
  fun i k => (withhold flag p i k).getD (own i k)

theorem withhold_flagged {flag : Fin n → Bool} (p : Published n t) {i : Fin n}
    (h : flag i = true) (k : Fin t) : withhold flag p i k = none := by
  simp [withhold, h]

theorem withhold_unflagged {flag : Fin n → Bool} (p : Published n t) {i : Fin n}
    (h : flag i = false) (k : Fin t) : withhold flag p i k = p i k := by
  simp [withhold, h]

theorem withhold_idem (flag : Fin n → Bool) (p : Published n t) :
    withhold flag (withhold flag p) = withhold flag p := by
  funext i k
  by_cases h : flag i <;> simp [withhold, h]

theorem deploy_flagged {flag : Fin n → Bool} (p : Published n t) (own : Fin n → Fin t → ℝ)
    {i : Fin n} (h : flag i = true) (k : Fin t) : deploy flag p own i k = own i k := by
  simp [deploy, withhold, h]

theorem deploy_unflagged {flag : Fin n → Bool} {p : Published n t} (own : Fin n → Fin t → ℝ)
    {i : Fin n} {k : Fin t} {v : ℝ} (h : flag i = false) (hv : p i k = some v) :
    deploy flag p own i k = v := by
  simp [deploy, withhold, h, hv]

theorem withheld_le_absent (flag : Fin n → Bool) (p : Published n t) (k : Fin t) :
    withheld flag ≤ absent (withhold flag p) k := by
  apply Finset.card_le_card
  intro i hi
  simp only [Finset.mem_filter, Finset.mem_univ, true_and] at hi ⊢
  simp [withhold, hi]

theorem absent_eq_withheld (flag : Fin n → Bool) (p : Published n t) (k : Fin t)
    (hp : ∀ i, flag i = false → (p i k).isSome = true) :
    absent (withhold flag p) k = withheld flag := by
  unfold absent withheld
  congr 1
  ext i
  simp only [Finset.mem_filter, Finset.mem_univ, true_and]
  cases hf : flag i
  · have hs := hp i hf
    simp only [withhold, hf, Bool.false_eq_true, ite_false]
    cases hq : p i k with
    | none => simp [hq] at hs
    | some v => simp
  · simp [withhold, hf]

theorem absent_ne_withheld_example :
    absent (withhold (fun _ : Fin 1 => false) (fun _ _ => (none : Option ℝ))) (0 : Fin 1) ≠
      withheld (fun _ : Fin 1 => false) := by
  simp [absent, withheld, withhold]

end Trech.Methods.Withhold
