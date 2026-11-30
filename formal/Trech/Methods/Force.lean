module

public import Mathlib.Algebra.BigOperators.Ring.Finset
public import Mathlib.Algebra.BigOperators.Field
public import Mathlib.Data.Matrix.Mul
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Lattice
import Mathlib.Tactic.Ring
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.LinearCombination

/-!
# Guo body force of the flow lattice

Role: `method_property`. `flowStep` in `src/core/LatticeKinetic.cpp` (the flow lattice of
`lattice_convective`, and every flow advance with a body force) adds a body force density `g`
per cell with Guo's scheme: the velocity is taken at the half step, `u = (m + g/2) / ρ`, the
equilibrium is built at that `u`, and the forcing population

  `s_k = w_k ((c_k - u)·g / cs2 + (c_k·u)(c_k·g) / cs2²)`

enters the two-relaxation-time collision with the factors `(1 - ω₊/2)` on its even part and
`(1 - ω₋/2)` on its odd part. These theorems say why that adds exactly `g` of momentum and no
mass per step; they name no material.

Velocity directions are a finite type `Q`, axes a finite type `D`, dot products Mathlib's
`dotProduct` (`⬝ᵥ`). The velocity-set hypotheses are the lattice moments `∑ w = 1`,
`∑ w c_i = 0`, `∑ w c_i c_j = cs2 δ_ij` and the third moment `∑ w c_a c_i c_j = 0`.

* `guo_sum`: the forcing populations sum to zero (no mass).
* `guo_moment`: their first moment along any axis is `g_a` (needs the third moment).
* `feq_sum`, `feq_moment`: the second-order equilibrium carries `ρ` and `ρ u`.
* `forcedTRT_sum`: the forced collision conserves the cell's mass.
* `forcedTRT_moment`: for any odd direction weight `e` the forced collision's moment is
  `m - ω₋ (m - P) + (1 - ω₋/2) G`, with `P` the equilibrium's moment and `G` the source's.
* `forcedTRT_gain`: with the half-step velocity (`P = m + G/2`) the gain is exactly `G`,
  whatever the relaxation rates.
* `no_halfStep_gain`: without it (`P = m`) the gain is `(1 - ω₋/2) G`, which is not `G`.
* `guo_step`: the whole cell step: mass `ρ` kept, momentum `m_a + g_a` along every axis.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`flowStep`). The
engine checks the velocity-set hypotheses once per built flow lattice
(`src/core/LatticeContinuum.cpp`, `Lattice::checkLaws`, `lattice.flow.third_moments`).

Conformance: `tests/test_formal_laws.cpp` (`forcePairs`) drives the classic kernel on D2Q9 and
D3Q19 cells with random states and forces, and checks the mass, the momentum gain, the
half-step velocity and the gain of a periodic box over many steps.
-/

@[expose] public section

open Finset

namespace Trech.Methods.Force

variable {Q : Type*} [Fintype Q] {D : Type*} [Fintype D] [DecidableEq D]

omit [DecidableEq D] in
/-- A weighted first moment through a dot product. -/
theorem wsum_dot (v : Q → ℝ) (c : Q → D → ℝ) (μ : D → ℝ)
    (hv : ∀ i, ∑ k, v k * c k i = μ i) (x : D → ℝ) :
    ∑ k, v k * (c k ⬝ᵥ x) = μ ⬝ᵥ x := by
  simp only [dotProduct, Finset.mul_sum]
  rw [Finset.sum_comm]
  refine Finset.sum_congr rfl (fun i _ => ?_)
  rw [← hv i, Finset.sum_mul]
  exact Finset.sum_congr rfl (fun k _ => by ring)

omit [DecidableEq D] in
/-- A weighted second moment through two dot products. -/
theorem wsum_dot_dot (v : Q → ℝ) (c : Q → D → ℝ) (M : D → D → ℝ)
    (hv : ∀ i j, ∑ k, v k * c k i * c k j = M i j) (x y : D → ℝ) :
    ∑ k, v k * (c k ⬝ᵥ x) * (c k ⬝ᵥ y) = ∑ i, ∑ j, M i j * (x i * y j) := by
  have e : ∀ k, v k * (c k ⬝ᵥ x) * (c k ⬝ᵥ y) =
      ∑ i, ∑ j, v k * c k i * c k j * (x i * y j) := by
    intro k
    rw [mul_assoc, dotProduct, dotProduct, Finset.sum_mul_sum, Finset.mul_sum]
    refine Finset.sum_congr rfl (fun i _ => ?_)
    rw [Finset.mul_sum]
    exact Finset.sum_congr rfl (fun j _ => by ring)
  rw [Finset.sum_congr rfl (fun k _ => e k), Finset.sum_comm]
  refine Finset.sum_congr rfl (fun i _ => ?_)
  rw [Finset.sum_comm]
  refine Finset.sum_congr rfl (fun j _ => ?_)
  rw [← hv i j, Finset.sum_mul]

theorem delta_dot (s : ℝ) (a : D) (x : D → ℝ) :
    (fun i => s * if a = i then 1 else 0) ⬝ᵥ x = s * x a := by
  simp [dotProduct, mul_ite, ite_mul]

theorem delta_double_sum (s : ℝ) (x y : D → ℝ) :
    ∑ i, ∑ j, s * (if i = j then 1 else 0) * (x i * y j) = s * (x ⬝ᵥ y) := by
  simp [dotProduct, Finset.mul_sum, mul_ite, ite_mul]

/-- Guo's forcing population at velocity `u` for force density `g`. -/
noncomputable def guo (w : Q → ℝ) (c : Q → D → ℝ) (cs2 : ℝ) (u g : D → ℝ) (k : Q) : ℝ :=
  w k * (((c k ⬝ᵥ g) - (u ⬝ᵥ g)) / cs2 + (c k ⬝ᵥ u) * (c k ⬝ᵥ g) / (cs2 * cs2))

/-- The second-order equilibrium at density `ρ` and velocity `u`. -/
noncomputable def feq (w : Q → ℝ) (c : Q → D → ℝ) (cs2 ρ : ℝ) (u : D → ℝ) (k : Q) : ℝ :=
  w k * ρ * (1 + (c k ⬝ᵥ u) / cs2 + (c k ⬝ᵥ u) * (c k ⬝ᵥ u) / (2 * (cs2 * cs2))
    - (u ⬝ᵥ u) / (2 * cs2))

section Moments

variable (w : Q → ℝ) (c : Q → D → ℝ) (cs2 : ℝ)
  (hw : ∑ k, w k = 1)
  (h1 : ∀ i, ∑ k, w k * c k i = 0)
  (h2 : ∀ i j, ∑ k, w k * c k i * c k j = cs2 * if i = j then 1 else 0)
  (h3 : ∀ a i j, ∑ k, w k * c k a * c k i * c k j = 0)
include hw h1 h2

theorem guo_sum (hcs : cs2 ≠ 0) (u g : D → ℝ) : ∑ k, guo w c cs2 u g k = 0 := by
  have s1 : ∑ k, w k * (c k ⬝ᵥ g) = 0 := by
    rw [wsum_dot w c 0 (fun i => by simpa using h1 i) g]
    simp
  have s2 : ∑ k, w k * (c k ⬝ᵥ u) * (c k ⬝ᵥ g) = cs2 * (u ⬝ᵥ g) := by
    rw [wsum_dot_dot w c _ h2 u g, delta_double_sum]
  have split : ∑ k, guo w c cs2 u g k =
      (∑ k, w k * (c k ⬝ᵥ g)) / cs2 - (∑ k, w k) * (u ⬝ᵥ g) / cs2
        + (∑ k, w k * (c k ⬝ᵥ u) * (c k ⬝ᵥ g)) / (cs2 * cs2) := by
    simp only [Finset.sum_div, Finset.sum_mul, ← Finset.sum_sub_distrib, ← Finset.sum_add_distrib]
    exact Finset.sum_congr rfl (fun k _ => by unfold guo; ring)
  rw [split, s1, s2, hw]
  field_simp
  ring

omit hw in
include h3 in
theorem guo_moment (hcs : cs2 ≠ 0) (u g : D → ℝ) (a : D) :
    ∑ k, c k a * guo w c cs2 u g k = g a := by
  have t1 : ∑ k, (w k * c k a) * (c k ⬝ᵥ g) = cs2 * g a := by
    rw [wsum_dot (fun k => w k * c k a) c (fun i => cs2 * if a = i then 1 else 0)
      (fun i => h2 a i) g, delta_dot]
  have t3 : ∑ k, (w k * c k a) * (c k ⬝ᵥ u) * (c k ⬝ᵥ g) = 0 := by
    rw [wsum_dot_dot (fun k => w k * c k a) c (fun _ _ => 0) (fun i j => h3 a i j) u g]
    simp
  have split : ∑ k, c k a * guo w c cs2 u g k =
      (∑ k, (w k * c k a) * (c k ⬝ᵥ g)) / cs2 - (∑ k, w k * c k a) * (u ⬝ᵥ g) / cs2
        + (∑ k, (w k * c k a) * (c k ⬝ᵥ u) * (c k ⬝ᵥ g)) / (cs2 * cs2) := by
    simp only [Finset.sum_div, Finset.sum_mul, ← Finset.sum_sub_distrib, ← Finset.sum_add_distrib]
    exact Finset.sum_congr rfl (fun k _ => by unfold guo; ring)
  rw [split, t1, t3, h1 a]
  field_simp
  ring

theorem feq_sum (hcs : cs2 ≠ 0) (ρ : ℝ) (u : D → ℝ) : ∑ k, feq w c cs2 ρ u k = ρ := by
  have s1 : ∑ k, w k * (c k ⬝ᵥ u) = 0 := by
    rw [wsum_dot w c 0 (fun i => by simpa using h1 i) u]
    simp
  have s2 : ∑ k, w k * (c k ⬝ᵥ u) * (c k ⬝ᵥ u) = cs2 * (u ⬝ᵥ u) := by
    rw [wsum_dot_dot w c _ h2 u u, delta_double_sum]
  have split : ∑ k, feq w c cs2 ρ u k =
      ρ * ((∑ k, w k) + (∑ k, w k * (c k ⬝ᵥ u)) / cs2
        + (∑ k, w k * (c k ⬝ᵥ u) * (c k ⬝ᵥ u)) / (2 * (cs2 * cs2))
        - (∑ k, w k) * (u ⬝ᵥ u) / (2 * cs2)) := by
    simp only [Finset.sum_div, Finset.sum_mul, Finset.mul_sum, ← Finset.sum_sub_distrib,
      ← Finset.sum_add_distrib]
    exact Finset.sum_congr rfl (fun k _ => by unfold feq; ring)
  rw [split, s1, s2, hw]
  field_simp
  ring

omit hw in
include h3 in
theorem feq_moment (hcs : cs2 ≠ 0) (ρ : ℝ) (u : D → ℝ) (a : D) :
    ∑ k, c k a * feq w c cs2 ρ u k = ρ * u a := by
  have t1 : ∑ k, (w k * c k a) * (c k ⬝ᵥ u) = cs2 * u a := by
    rw [wsum_dot (fun k => w k * c k a) c (fun i => cs2 * if a = i then 1 else 0)
      (fun i => h2 a i) u, delta_dot]
  have t2 : ∑ k, (w k * c k a) * (c k ⬝ᵥ u) * (c k ⬝ᵥ u) = 0 := by
    rw [wsum_dot_dot (fun k => w k * c k a) c (fun _ _ => 0) (fun i j => h3 a i j) u u]
    simp
  have split : ∑ k, c k a * feq w c cs2 ρ u k =
      ρ * ((∑ k, w k * c k a) + (∑ k, (w k * c k a) * (c k ⬝ᵥ u)) / cs2
        + (∑ k, (w k * c k a) * (c k ⬝ᵥ u) * (c k ⬝ᵥ u)) / (2 * (cs2 * cs2))
        - (∑ k, w k * c k a) * (u ⬝ᵥ u) / (2 * cs2)) := by
    simp only [Finset.sum_div, Finset.sum_mul, Finset.mul_sum, ← Finset.sum_sub_distrib,
      ← Finset.sum_add_distrib]
    exact Finset.sum_congr rfl (fun k _ => by unfold feq; ring)
  rw [split, t1, t2, h1 a]
  field_simp
  ring

end Moments

/-- The forced two-relaxation-time collision of `flowStep`: `relaxTRT` plus the even part of the
source times `1 - ω₊/2` and its odd part times `1 - ω₋/2`. -/
noncomputable def forcedTRT (ωp ωm : ℝ) (opp : Q ≃ Q) (f q s : Q → ℝ) (k : Q) : ℝ :=
  Trech.Methods.Lattice.relaxTRT ωp ωm opp f q k
    + (1 - ωp / 2) * ((s k + s (opp k)) / 2) + (1 - ωm / 2) * ((s k - s (opp k)) / 2)

theorem forcedTRT_sum (ωp ωm : ℝ) (opp : Q ≃ Q) (f q s : Q → ℝ)
    (h : ∑ k, q k = ∑ k, f k) (hs : ∑ k, s k = 0) :
    ∑ k, forcedTRT ωp ωm opp f q s k = ∑ k, f k := by
  have hso : ∑ k, s (opp k) = ∑ k, s k := Equiv.sum_comp opp s
  have e : ∀ k, forcedTRT ωp ωm opp f q s k =
      Trech.Methods.Lattice.relaxTRT ωp ωm opp f q k
        + ((1 - ωp / 2) / 2 + (1 - ωm / 2) / 2) * s k
        + ((1 - ωp / 2) / 2 - (1 - ωm / 2) / 2) * s (opp k) := by
    intro k
    unfold forcedTRT
    ring
  rw [Finset.sum_congr rfl (fun k _ => e k), Finset.sum_add_distrib, Finset.sum_add_distrib,
    ← Finset.mul_sum, ← Finset.mul_sum, hso, hs, Trech.Methods.Lattice.relaxTRT_sum_eq _ _ _ _ _ h]
  ring

/-- An odd direction weight (`e ∘ opp = -e`) turns `x ∘ opp` into `-x` under the weighted sum. -/
theorem odd_sum (opp : Q ≃ Q) (e : Q → ℝ) (he : ∀ k, e (opp k) = -e k) (x : Q → ℝ) :
    ∑ k, e k * x (opp k) = -∑ k, e k * x k := by
  have h' : ∀ i, e (opp.symm i) = -e i := by
    intro i
    have := he (opp.symm i)
    rw [Equiv.apply_symm_apply] at this
    linear_combination this
  rw [← Equiv.sum_comp opp.symm (fun k => e k * x (opp k))]
  simp only [Equiv.apply_symm_apply, h', neg_mul, Finset.sum_neg_distrib]

theorem forcedTRT_moment (ωp ωm : ℝ) (opp : Q ≃ Q) (f q s e : Q → ℝ)
    (he : ∀ k, e (opp k) = -e k) (m P G : ℝ)
    (hf : ∑ k, e k * f k = m) (hq : ∑ k, e k * q k = P) (hs : ∑ k, e k * s k = G) :
    ∑ k, e k * forcedTRT ωp ωm opp f q s k = m - ωm * (m - P) + (1 - ωm / 2) * G := by
  have expand : ∀ k, e k * forcedTRT ωp ωm opp f q s k =
      (1 - ωp / 2 - ωm / 2) * (e k * f k) + (ωm / 2 - ωp / 2) * (e k * f (opp k))
        + (ωp / 2 + ωm / 2) * (e k * q k) + (ωp / 2 - ωm / 2) * (e k * q (opp k))
        + ((1 - ωp / 2) / 2 + (1 - ωm / 2) / 2) * (e k * s k)
        + ((1 - ωp / 2) / 2 - (1 - ωm / 2) / 2) * (e k * s (opp k)) := by
    intro k
    unfold forcedTRT Trech.Methods.Lattice.relaxTRT
    ring
  rw [Finset.sum_congr rfl (fun k _ => expand k)]
  simp only [Finset.sum_add_distrib, ← Finset.mul_sum]
  rw [odd_sum opp e he f, odd_sum opp e he q, odd_sum opp e he s, hf, hq, hs]
  ring

/-- With the half-step velocity the equilibrium carries `m + G/2`, and the step gains exactly
`G`, independent of both relaxation rates. -/
theorem forcedTRT_gain (ωp ωm : ℝ) (opp : Q ≃ Q) (f q s e : Q → ℝ)
    (he : ∀ k, e (opp k) = -e k) (m G : ℝ)
    (hf : ∑ k, e k * f k = m) (hq : ∑ k, e k * q k = m + G / 2) (hs : ∑ k, e k * s k = G) :
    ∑ k, e k * forcedTRT ωp ωm opp f q s k = m + G := by
  rw [forcedTRT_moment ωp ωm opp f q s e he m (m + G / 2) G hf hq hs]
  ring

/-- Without the half-step velocity (equilibrium at `m`) the gain is `(1 - ω₋/2) G`, not `G`. -/
theorem no_halfStep_gain (ωm m G : ℝ) (hω : ωm ≠ 0) (hG : G ≠ 0) :
    m - ωm * (m - m) + (1 - ωm / 2) * G ≠ m + G := by
  intro h
  have hz : ωm * G = 0 := by linear_combination (-2) * h
  rcases mul_eq_zero.mp hz with h' | h'
  · exact hω h'
  · exact hG h'

/-- One forced cell step of `flowStep`: with `ρ = ∑ f`, `m = ∑ c f`, the half-step velocity
`u = (m + g/2) / ρ`, the equilibrium and Guo source at `u`, the collision keeps the mass and
adds `g` to the momentum along every axis. -/
theorem guo_step (w : Q → ℝ) (c : Q → D → ℝ) (cs2 ωp ωm : ℝ) (opp : Q ≃ Q)
    (hw : ∑ k, w k = 1)
    (h1 : ∀ i, ∑ k, w k * c k i = 0)
    (h2 : ∀ i j, ∑ k, w k * c k i * c k j = cs2 * if i = j then 1 else 0)
    (h3 : ∀ a i j, ∑ k, w k * c k a * c k i * c k j = 0)
    (hopp : ∀ k a, c (opp k) a = -c k a)
    (hcs : cs2 ≠ 0) (f : Q → ℝ) (g : D → ℝ) (hρ : ∑ k, f k ≠ 0) :
    let ρ := ∑ k, f k
    let m : D → ℝ := fun a => ∑ k, c k a * f k
    let u : D → ℝ := fun a => (m a + g a / 2) / ρ
    (∑ k, forcedTRT ωp ωm opp f (feq w c cs2 ρ u) (guo w c cs2 u g) k = ρ) ∧
      ∀ a, ∑ k, c k a * forcedTRT ωp ωm opp f (feq w c cs2 ρ u) (guo w c cs2 u g) k
        = m a + g a := by
  intro ρ m u
  refine ⟨?_, fun a => ?_⟩
  · exact forcedTRT_sum ωp ωm opp f _ _ (feq_sum w c cs2 hw h1 h2 hcs ρ u)
      (guo_sum w c cs2 hw h1 h2 hcs u g)
  · refine forcedTRT_gain ωp ωm opp f _ _ (fun k => c k a) (fun k => hopp k a) (m a) (g a)
      rfl ?_ (guo_moment w c cs2 h1 h2 h3 hcs u g a)
    rw [feq_moment w c cs2 h1 h2 h3 hcs ρ u a]
    show ρ * ((m a + g a / 2) / ρ) = m a + g a / 2
    have hρ' : ρ ≠ 0 := hρ
    field_simp

end Trech.Methods.Force
