module

public import Mathlib.Algebra.BigOperators.Group.Finset.Basic
public import Mathlib.Basic.Real.Basic
public import Mathlib.Algebra.BigOperators.Group.Finset.Piecewise
public import Mathlib.Algebra.Order.BigOperators.Group.Finset
public import Mathlib.Algebra.BigOperators.Ring.Finset
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Ring

/-!
# Equal-and-opposite pair exchange (`ctx.interact`)

Classic implementation: `src/ml/PairInteraction.cpp` applies the same inferred rate and
increment with opposite signs for an antisymmetric field, including arbitration corrections.
It adds the increment and the rate times the common step size before updating each member.
Over the reals and without bound clipping, this preserves the sum. The proof uses Mathlib's
ring normalization for the distributivity and additive inverse identities. Classic conformance
is in `tests/test_formal_laws.cpp`, with a tolerance for floating-point accumulation.

## Capacity-weighted exchange (2026-12-16)

An antisymmetric field may name a per-element `capacity` (a heat capacity for a temperature, a
volume for a concentration). The stage output is then the exchanged quantity's flow, the engine
accumulates it with opposite signs as above, and each member divides its own net receipt by its
own capacity before it is applied. Unequal capacities then keep `∑ cᵢ xᵢ` (the energy, the
amount of solute), not `∑ xᵢ`.

* `capacity_exchange_preserves_weighted_sum`: one pair, nonzero capacities.
* `capacity_receipts_preserve_weighted_sum`: a population whose net receipts sum to zero (what
  the antisymmetric accumulation gives) keeps its capacity-weighted total.

## Limited exchange (2026-12-16)

A field declared `bounds: "limit"` keeps its bounds by scaling each pair's exchange instead of
clamping members (a Zalesak flux limiter). Member `e` gets a gain allowance `R⁺ₑ` with
`R⁺ₑ · (its total incoming exchange) ≤ (its room below the upper bound)`, and likewise a loss
allowance `R⁻ₑ`; a pair moving `q > 0` into `a` from `b` is scaled by `min(R⁺ₐ, R⁻ᵦ)`.

* `limited_receipts_sum_zero`: one factor scales both members' shares, so the receipts of the
  limited exchange still sum to zero and `capacity_receipts_preserve_weighted_sum` applies.
* `limited_gain_within_room` / `limited_loss_within_room`: a member's limited net receipt stays
  within its room, whatever its outgoing (incoming) exchanges were scaled by.
* `within_upper_bound` / `within_lower_bound`: a receipt within the room, divided by a positive
  capacity, keeps the member inside its bound.
-/

@[expose] public section

open Finset

namespace Trech.Methods.PairInteraction

/-- Both increments and time-integrated rates cancel in an antisymmetric pair. -/
theorem exchange_preserves_sum (a b increment rate dt : ℝ) :
    (a + (increment + rate * dt)) + (b + (-increment + -rate * dt)) = a + b := by
  ring

/-- A pair that exchanges a quantity `q` through nonzero capacities keeps the weighted total:
member `a` receives `q / ca`, member `b` gives `q / cb`. -/
theorem capacity_exchange_preserves_weighted_sum (a b ca cb q : ℝ) (ha : ca ≠ 0) (hb : cb ≠ 0) :
    ca * (a + q / ca) + cb * (b + -q / cb) = ca * a + cb * b := by
  field_simp
  ring

/-- Over a population, dividing each net receipt `r i` by its own nonzero capacity changes the
capacity-weighted total by the sum of the receipts, which an antisymmetric exchange makes 0. -/
theorem capacity_receipts_preserve_weighted_sum {ι : Type*} (s : Finset ι) (c x r : ι → ℝ)
    (hc : ∀ i ∈ s, c i ≠ 0) (hr : ∑ i ∈ s, r i = 0) :
    ∑ i ∈ s, c i * (x i + r i / c i) = ∑ i ∈ s, c i * x i := by
  have step : ∀ i ∈ s, c i * (x i + r i / c i) = c i * x i + r i := by
    intro i hi
    field_simp [hc i hi]
  rw [sum_congr rfl step, sum_add_distrib, hr, add_zero]

/-- The limiter scales a pair's exchange `q p` by one factor `k p` for both members, so over pairs
`t` whose members `a p`, `b p` lie in the population `s` the members' net receipts sum to 0. -/
theorem limited_receipts_sum_zero {ι π : Type*} [DecidableEq ι] (s : Finset ι) (t : Finset π)
    (a b : π → ι) (k q : π → ℝ) (ha : ∀ p ∈ t, a p ∈ s) (hb : ∀ p ∈ t, b p ∈ s) :
    ∑ i ∈ s, ∑ p ∈ t, ((if a p = i then k p * q p else 0) +
      (if b p = i then -(k p * q p) else 0)) = 0 := by
  rw [sum_comm]
  apply sum_eq_zero
  intro p hp
  rw [sum_add_distrib, sum_ite_eq s (a p) (fun _ => k p * q p),
    sum_ite_eq s (b p) (fun _ => -(k p * q p))]
  simp [ha p hp, hb p hp]

/-- A member's contributions `c p` scaled by nonnegative factors `k p`, each at most the member's
gain allowance `R` where the contribution is incoming, sum to at most its room `Q` when
`R` times its total incoming exchange fits in `Q`. Outgoing contributions only lower the sum. -/
theorem limited_gain_within_room {π : Type*} (t : Finset π) (c k : π → ℝ) (R Q : ℝ)
    (hk0 : ∀ p ∈ t, 0 ≤ k p) (hkR : ∀ p ∈ t, 0 < c p → k p ≤ R)
    (hroom : R * ∑ p ∈ t, (if 0 < c p then c p else 0) ≤ Q) :
    ∑ p ∈ t, k p * c p ≤ Q := by
  refine le_trans ?_ hroom
  rw [mul_sum]
  apply sum_le_sum
  intro p hp
  split_ifs with h
  · exact mul_le_mul_of_nonneg_right (hkR p hp h) h.le
  · rw [mul_zero]
    exact mul_nonpos_of_nonneg_of_nonpos (hk0 p hp) (not_lt.mp h)

/-- The loss side: scaled by at most the loss allowance `R` where the contribution is outgoing,
the member gives at most its room `Q` above the lower bound. -/
theorem limited_loss_within_room {π : Type*} (t : Finset π) (c k : π → ℝ) (R Q : ℝ)
    (hk0 : ∀ p ∈ t, 0 ≤ k p) (hkR : ∀ p ∈ t, c p < 0 → k p ≤ R)
    (hroom : R * ∑ p ∈ t, (if c p < 0 then -c p else 0) ≤ Q) :
    -Q ≤ ∑ p ∈ t, k p * c p := by
  have h := limited_gain_within_room t (fun p => -c p) k R Q hk0
    (fun p hp hc => hkR p hp (neg_pos.mp hc)) (by simpa only [neg_pos] using hroom)
  simp only [mul_neg, sum_neg_distrib] at h
  linarith

/-- A net receipt `r` of the exchanged quantity within the room `(M - x) · C` below the upper
bound keeps a member of positive capacity `C` at or below `M`. -/
theorem within_upper_bound (x r C M : ℝ) (hC : 0 < C) (h : r ≤ (M - x) * C) : x + r / C ≤ M := by
  rw [← le_sub_iff_add_le', div_le_iff₀ hC]
  exact h

/-- The lower bound: a loss within the room `(x - m) · C` keeps the member at or above `m`. -/
theorem within_lower_bound (x r C m : ℝ) (hC : 0 < C) (h : -((x - m) * C) ≤ r) : m ≤ x + r / C := by
  have : -(x - m) ≤ r / C := by rw [le_div_iff₀ hC]; linarith
  linarith

end Trech.Methods.PairInteraction
