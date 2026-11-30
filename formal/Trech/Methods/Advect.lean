module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Data.Matrix.Mul
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Force
import Mathlib.Tactic.Ring
import Mathlib.Tactic.FieldSimp

/-!
# Advection flux of the scalar lattice

Role: `method_property`. `scalarStep` in `src/core/LatticeKinetic.cpp` (the scalar lattice of
`lattice_convective`, and any scalar advance with a prescribed velocity) relaxes each cell toward
the advected equilibrium `g_q = w_q v (1 + c_q · u / cs2)`, with `v` the cell's value and `u` the
flow velocity (`ux`/`uy`/`uz` of the flow lattice, or the prescribed advection arrays), and adds
the source as `w_q · a`. These theorems say how that carries the scalar at the flow velocity; they
name no material.

* `advEq_moment`: the advected equilibrium's first moment is `v u_a`: the scalar's equilibrium
  flux is its value carried at the flow velocity.
* `scalarTRT_flux`: the collision's flux along an axis is `J − ω₋ (J − v u_a)`: the flux relaxes
  toward `v u_a` at the odd rate, and the source adds none.
* `flux_deviation`: so the deviation `J − v u_a` is multiplied by `1 − ω₋` per collision, and at
  `ω₋ = 1` the flux leaving the collision is exactly `v u_a` (`flux_rate_one`).
* `flux_total`: summed over cells with one velocity `u_a`, a box whose total flux equals
  `u_a` times its total value keeps it through the collision; with conservative streaming and no
  source the scalar's centre therefore drifts at exactly `u_a` per step.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`scalarStep`).

Conformance: `tests/test_formal_laws.cpp` (`advectPairs`) drives the classic kernel on random
D2Q5 and D3Q7 cells with random velocities and on a periodic box advected at a uniform velocity.
-/

@[expose] public section

open Finset

namespace Trech.Methods.Advect

variable {Q : Type*} [Fintype Q] {D : Type*} [Fintype D] [DecidableEq D]

/-- The advected equilibrium of the scalar lattice. -/
noncomputable def advEq (w : Q → ℝ) (c : Q → D → ℝ) (cs2 v : ℝ) (u : D → ℝ) (k : Q) : ℝ :=
  w k * v * (1 + (c k ⬝ᵥ u) / cs2)

theorem advEq_moment (w : Q → ℝ) (c : Q → D → ℝ) (cs2 : ℝ)
    (h1 : ∀ i, ∑ k, w k * c k i = 0)
    (h2 : ∀ i j, ∑ k, w k * c k i * c k j = cs2 * if i = j then 1 else 0)
    (hcs : cs2 ≠ 0) (v : ℝ) (u : D → ℝ) (a : D) :
    ∑ k, c k a * advEq w c cs2 v u k = v * u a := by
  have t1 : ∑ k, (w k * c k a) * (c k ⬝ᵥ u) = cs2 * u a := by
    rw [Trech.Methods.Force.wsum_dot (fun k => w k * c k a) c
      (fun i => cs2 * if a = i then 1 else 0) (fun i => h2 a i) u,
      Trech.Methods.Force.delta_dot]
  have split : ∑ k, c k a * advEq w c cs2 v u k =
      v * ((∑ k, w k * c k a) + (∑ k, (w k * c k a) * (c k ⬝ᵥ u)) / cs2) := by
    simp only [Finset.sum_div, Finset.mul_sum, ← Finset.sum_add_distrib]
    exact Finset.sum_congr rfl (fun k _ => by unfold advEq; ring)
  rw [split, t1, h1 a]
  field_simp
  ring

omit [Fintype D] [DecidableEq D] in
theorem scalarTRT_flux (ωp ωm : ℝ) (opp : Q ≃ Q) (g q w e : Q → ℝ)
    (he : ∀ k, e (opp k) = -e k) (hw : ∑ k, e k * w k = 0) (src J P : ℝ)
    (hg : ∑ k, e k * g k = J) (hq : ∑ k, e k * q k = P) :
    ∑ k, e k * (Trech.Methods.Lattice.relaxTRT ωp ωm opp g q k + w k * src) =
      J - ωm * (J - P) := by
  have base := Trech.Methods.Force.forcedTRT_moment ωp ωm opp g q (fun _ => 0) e he J P 0 hg hq
    (by simp)
  have e1 : ∀ k, e k * (Trech.Methods.Lattice.relaxTRT ωp ωm opp g q k + w k * src) =
      e k * Trech.Methods.Force.forcedTRT ωp ωm opp g q (fun _ => 0) k + src * (e k * w k) := by
    intro k
    unfold Trech.Methods.Force.forcedTRT
    ring
  rw [Finset.sum_congr rfl (fun k _ => e1 k), Finset.sum_add_distrib, base, ← Finset.mul_sum, hw]
  ring

theorem flux_deviation (ωm J P : ℝ) : (J - ωm * (J - P)) - P = (1 - ωm) * (J - P) := by ring

theorem flux_rate_one (J P : ℝ) : J - 1 * (J - P) = P := by ring

theorem flux_total {C : Type*} [Fintype C] (ωm ua : ℝ) (J v : C → ℝ)
    (h : ∑ i, J i = ua * ∑ i, v i) :
    ∑ i, (J i - ωm * (J i - v i * ua)) = ua * ∑ i, v i := by
  have e : ∀ i, J i - ωm * (J i - v i * ua) = (1 - ωm) * J i + ωm * ua * v i := fun i => by ring
  rw [Finset.sum_congr rfl (fun i _ => e i), Finset.sum_add_distrib, ← Finset.mul_sum,
    ← Finset.mul_sum, h]
  ring

end Trech.Methods.Advect
