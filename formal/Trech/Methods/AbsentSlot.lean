module

public import Mathlib.Basic.Real.Basic
public import Mathlib.Data.Finset.Lattice.Fold
public import Trech.Methods.Domain
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum

/-!
# Absent slots of a set model (`ctx.lift`)

Role: `method_property`. A `generic_surrogate_v3` set network has a fixed number of element
slots. `GroupHierarchy::run` in `src/ml/GroupHierarchy.cpp` (the running path of `ctx.lift`)
fills the slots a group does not
use: the mask feature `present` is 0, every other member feature is the model's `input_mean`.
The lift trainer (`tools/torch/trech_torch/hierarchy.py`, `lift_np`) fills its own training
rows the same way, and `train_surrogate.input_domain` measures the trained domain on those rows:
`standardized_radius[i]` is the largest `|z_i|` seen, and the occupancy histogram counts the
filled values. These theorems state when such a filled slot passes the engine's per-feature
checks (`GenericSurrogate::coverageVector`).

* `fill_mean_zero`: a feature filled with its mean standardises to exactly zero.
* `radius_nonneg`, `fill_mean_in_domain`: so it is never out of domain, at any trained radius
  and any non-negative tolerance.
* `fill_seen_in_domain`: a fill value the training rows contain is within the trained radius.
* `fill_seen_not_starved`: and its occupancy bin is populated (`Domain.training_value_not_starved`).
* `mask_unseen_out_of_domain`: the mask is the exception. Its fill 0 is not its mean, and when
  training never saw that slot absent the fill can lie outside the trained radius (pooled mean
  3/4, training values {1}). A group smaller than any trained group then reads out of domain.
* `mean_not_training_value`: the mean of the training values need not be one of them ({-1, 1}),
  so a mean-filled slot that training never filled can land in an empty bin (starved).

So an absent slot trips coverage exactly where training never saw that slot absent; it never
does where training did. Over the reals; the engine's `(x - mean) / std` of `x = mean` is
exactly 0 in IEEE-754 too. Conformance: `tests/test_formal_laws.cpp` runs `coverageVector` on
the fill of every slot of the committed lift fixtures.
-/

@[expose] public section

namespace Trech.Methods.AbsentSlot

/-- The engine's standardisation of a raw value. -/
noncomputable def stdz (μ σ x : ℝ) : ℝ := (x - μ) / σ

/-- The trained radius: the largest `|z|` over the training values. -/
noncomputable def radius (μ σ : ℝ) (T : Finset ℝ) (hT : T.Nonempty) : ℝ :=
  T.sup' hT fun t => |stdz μ σ t|

theorem fill_mean_zero (μ σ : ℝ) : stdz μ σ μ = 0 := by simp [stdz]

theorem radius_nonneg (μ σ : ℝ) (T : Finset ℝ) (hT : T.Nonempty) : 0 ≤ radius μ σ T hT := by
  obtain ⟨t, ht⟩ := hT
  exact le_trans (abs_nonneg _) (Finset.le_sup' (fun t => |stdz μ σ t|) ht)

/-- A mean-filled feature's excess over the trained radius is within any non-negative
tolerance: it is never named out of domain. -/
theorem fill_mean_in_domain (μ σ tol : ℝ) (T : Finset ℝ) (hT : T.Nonempty) (htol : 0 ≤ tol) :
    |stdz μ σ μ| - radius μ σ T hT ≤ tol := by
  rw [fill_mean_zero, abs_zero]
  linarith [radius_nonneg μ σ T hT]

theorem fill_seen_in_domain (μ σ : ℝ) (T : Finset ℝ) (hT : T.Nonempty) {v : ℝ} (hv : v ∈ T) :
    |stdz μ σ v| ≤ radius μ σ T hT :=
  Finset.le_sup' (fun t => |stdz μ σ t|) hv

/-- A fill value the training rows contain lands in a populated occupancy bin. -/
theorem fill_seen_not_starved (e : ℕ → ℝ) (n : ℕ) (he : Monotone e) (trainer : ℝ → ℕ)
    (htr : ∀ u, Domain.Contains e n (trainer u) u) (train : List ℝ) {v : ℝ} (hv : v ∈ train)
    {b : ℕ} (hb : Domain.Contains e n b v) : 0 < train.countP fun u => trainer u = b :=
  Domain.training_value_not_starved e n he trainer htr train hv hb

/-- The mask fill 0 can lie outside the trained radius when training never saw the slot
absent: pooled mean 3/4 (other slots were absent), this slot's training values {1}. -/
theorem mask_unseen_out_of_domain :
    radius (3 / 4) (1 / 2) {1} (Finset.singleton_nonempty 1) < |stdz (3 / 4) (1 / 2) 0| := by
  simp only [radius, Finset.sup'_singleton, stdz]
  norm_num [abs_of_pos, abs_of_neg]

/-- The mean of the training values need not be a training value. -/
theorem mean_not_training_value : ((-1 : ℝ) + 1) / 2 = 0 ∧ (0 : ℝ) ∉ ({-1, 1} : Finset ℝ) := by
  norm_num

end Trech.Methods.AbsentSlot
