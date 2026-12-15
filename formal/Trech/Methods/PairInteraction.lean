module

public import Mathlib.Algebra.BigOperators.Group.Finset.Basic
public import Mathlib.Basic.Real.Basic
import Mathlib.Tactic.FieldSimp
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

end Trech.Methods.PairInteraction
