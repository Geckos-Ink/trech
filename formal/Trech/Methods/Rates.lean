module

public import Mathlib.Basic.Real.Basic
public import Mathlib.Algebra.Order.Field.Basic
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Positivity
import Mathlib.Tactic.Ring

/-!
# Relaxation rates of the two-relaxation-time lattices

Role: `method_property`. `Lattice` in `src/core/LatticeContinuum.cpp` turns its physical
parameters into the two relaxation rates of each lattice (TRT: an even rate `ω₊` and an odd rate
`ω₋`), each the inverse of a relaxation time `τ`:

* flow: `ω₊ = 1/τ` with `τ ∈ (1/2, 5]`, and `ω₋ = 1/(1/2 + Λ/(τ − 1/2))` with the magic
  parameter `Λ > 0`;
* scalar: `τ₋ = 1/2 + D/cs2` for the diffusivity `D > 0`, `ω₋ = 1/τ₋`, and
  `ω₊ = 1/(1/2 + Λ/(τ₋ − 1/2))` with `Λ` declared or, by default, `(τ₋ − 1/2)/2`.

A collision multiplies a mode's distance from equilibrium by `1 − ω`, so a rate damps exactly
when `0 < ω < 2` (`damps_iff`). These theorems say that every rate the constructor builds lies in
that range, that the pair keeps its magic product, and that `D` and the viscosity are recovered.

* `rate_of_tau`: `τ > 1/2` gives `ω = 1/τ ∈ (0, 2)`.
* `paired_tau`, `paired_rate`: the paired time `1/2 + Λ/(τ − 1/2)` exceeds 1/2 for `Λ > 0`, so
  its rate lies in (0, 2) too; `magic_product`: `(τ₊ − 1/2)(τ₋ − 1/2) = Λ`.
* `scalar_tau`, `scalar_rates`: for `D > 0` and `cs2 > 0` both scalar rates lie in (0, 2);
  `default_scalar_plus`: the default `Λ` makes `ω₊ = 1` exactly, whatever `D`.
* `diffusivity_roundtrip`, `viscosity_roundtrip`: `cs2 (τ − 1/2)` returns `D` (and the
  viscosity `ν` that set `τ = 1/2 + ν/cs2`).
* `edge_undamped`: at `τ = 1/2` the rate is 2 and the mode flips sign without decaying.

In double precision `1/2 + D/cs2` rounds to exactly 1/2 once `D/cs2` is below about 5.5e-17,
where the default `Λ` is 0/0; the constructor therefore refuses any rate outside (0, 2) instead
of relying on the real-valued statement.

Classic implementation (the running path): `src/core/LatticeContinuum.cpp` (`Lattice::Lattice`).

Conformance: `tests/test_formal_laws.cpp` (`ratePairs`) builds lattices over a grid of `τ`, `Λ`
and `D` and checks the rates the engine reports.
-/

@[expose] public section

namespace Trech.Methods.Rates

/-- One collision multiplies a mode's distance from equilibrium by `1 − ω`; it decays exactly
when that factor has magnitude below 1. -/
theorem damps_iff (ω : ℝ) : |1 - ω| < 1 ↔ 0 < ω ∧ ω < 2 := by
  rw [abs_lt]
  constructor <;> intro h <;> constructor <;> linarith [h.1, h.2]

theorem rate_of_tau (τ : ℝ) (h : 1 / 2 < τ) : 0 < 1 / τ ∧ 1 / τ < 2 := by
  have hτ : 0 < τ := by linarith
  refine ⟨by positivity, ?_⟩
  rw [div_lt_iff₀ hτ]
  linarith

theorem paired_tau (Λ τ : ℝ) (hΛ : 0 < Λ) (h : 1 / 2 < τ) : 1 / 2 < 1 / 2 + Λ / (τ - 1 / 2) := by
  have : 0 < Λ / (τ - 1 / 2) := div_pos hΛ (by linarith)
  linarith

theorem paired_rate (Λ τ : ℝ) (hΛ : 0 < Λ) (h : 1 / 2 < τ) :
    0 < 1 / (1 / 2 + Λ / (τ - 1 / 2)) ∧ 1 / (1 / 2 + Λ / (τ - 1 / 2)) < 2 :=
  rate_of_tau _ (paired_tau Λ τ hΛ h)

theorem magic_product (Λ τ : ℝ) (h : 1 / 2 < τ) :
    ((1 / 2 + Λ / (τ - 1 / 2)) - 1 / 2) * (τ - 1 / 2) = Λ := by
  have hne : τ - 1 / 2 ≠ 0 := by linarith
  rw [add_sub_cancel_left]
  exact div_mul_cancel₀ Λ hne

theorem scalar_tau (D cs2 : ℝ) (hD : 0 < D) (hc : 0 < cs2) : 1 / 2 < 1 / 2 + D / cs2 := by
  have : 0 < D / cs2 := div_pos hD hc
  linarith

/-- Both scalar rates lie in (0, 2) for any positive diffusivity and positive magic. -/
theorem scalar_rates (D cs2 Λ : ℝ) (hD : 0 < D) (hc : 0 < cs2) (hΛ : 0 < Λ) :
    (0 < 1 / (1 / 2 + D / cs2) ∧ 1 / (1 / 2 + D / cs2) < 2) ∧
      (0 < 1 / (1 / 2 + Λ / ((1 / 2 + D / cs2) - 1 / 2)) ∧
        1 / (1 / 2 + Λ / ((1 / 2 + D / cs2) - 1 / 2)) < 2) :=
  ⟨rate_of_tau _ (scalar_tau D cs2 hD hc), paired_rate Λ _ hΛ (scalar_tau D cs2 hD hc)⟩

/-- The default scalar magic `(τ₋ − 1/2)/2` relaxes the even modes at exactly `ω₊ = 1`. -/
theorem default_scalar_plus (τm : ℝ) (h : 1 / 2 < τm) :
    1 / (1 / 2 + (1 / 2 * (τm - 1 / 2)) / (τm - 1 / 2)) = 1 := by
  have hne : τm - 1 / 2 ≠ 0 := by linarith
  rw [mul_div_assoc, div_self hne]
  norm_num

theorem diffusivity_roundtrip (D cs2 : ℝ) (hc : cs2 ≠ 0) : cs2 * ((1 / 2 + D / cs2) - 1 / 2) = D := by
  field_simp
  ring

theorem viscosity_roundtrip (ν cs2 : ℝ) (hc : cs2 ≠ 0) : cs2 * ((1 / 2 + ν / cs2) - 1 / 2) = ν :=
  diffusivity_roundtrip ν cs2 hc

/-- At `τ = 1/2` the rate is 2: the factor `1 − ω = −1` flips a mode without damping it. -/
theorem edge_undamped : 1 / (1 / 2 : ℝ) = 2 ∧ |1 - 1 / (1 / 2 : ℝ)| = 1 := by
  norm_num

end Trech.Methods.Rates
