module

public import Mathlib.Algebra.BigOperators.Fin
public import Mathlib.Data.Fin.VecNotation
public import Mathlib.Logic.Equiv.Defs
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Force
public import Trech.Methods.Advect
public import Trech.Methods.MovingWall
import Mathlib.Tactic.FinCases
import Mathlib.Tactic.NormNum

/-!
# The lattice velocity sets' moment tables

Role: `method_property`. The lattice laws (`Trech.Methods.Force`, `Trech.Methods.Advect`,
`Trech.Methods.MovingWall`) take the velocity set's moments as hypotheses: weights summing to 1,
zero first moments, second moments `cs2 δ`, zero third moments, and an opposite table that
negates every velocity and keeps its weight. This file writes the engine's four tables
(`src/core/LatticeContinuum.cpp`, `sets()`) as Lean data and proves those hypotheses about them,
so the laws hold for the tables themselves, not only for a table that satisfies them.

* `LatticeSet`: the moment hypotheses for a table `(w, c, cs2, opp)` in `d` dimensions.
* `d2q9`, `d3q19` (flow, `cs2 = 1/3`), `d2q5` (scalar, `cs2 = 1/3`), `d3q7` (scalar, `cs2 = 1/4`):
  each table satisfies `LatticeSet`.
* `d2q9_guo_step`, `d3q19_guo_step`: Guo forcing on the engine's flow tables keeps mass and adds
  exactly `g` of momentum, with no remaining hypothesis on the table.
* `d2q5_advEq_moment`, `d3q7_advEq_moment`: the advected equilibrium on the engine's scalar
  tables carries the flux `v u`.
* `d3q7_not_third`: the sound speed belongs to the table; D3Q7 with the flow sets' `1/3` fails.

Only the axes a set spans are its dimensions: a 2D set's second moment along z is 0, not `cs2`,
which is why `D` is `Fin 2` for D2Q5 and D2Q9.

Classic implementation (the running path): `src/core/LatticeContinuum.cpp` (`sets`).

Conformance: `tests/test_formal_laws.cpp` (`velocitySetPairs`) parses the tables below from this
file and requires the engine's tables (velocities, weights, `cs2`, opposites) to equal them.
The table lines keep the form `-- table <name> <field>` followed by one `![...]` literal so the
test can read them.
-/

@[expose] public section

open Finset

namespace Trech.Methods.VelocitySets

/-- The moment hypotheses the lattice laws take, for one velocity table. -/
structure LatticeSet {q d : ℕ} (w : Fin q → ℝ) (c : Fin q → Fin d → ℝ) (cs2 : ℝ)
    (opp : Fin q ≃ Fin q) : Prop where
  sum_w : ∑ k, w k = 1
  first : ∀ i, ∑ k, w k * c k i = 0
  second : ∀ i j, ∑ k, w k * c k i * c k j = cs2 * if i = j then 1 else 0
  third : ∀ a i j, ∑ k, w k * c k a * c k i * c k j = 0
  opp_c : ∀ k a, c (opp k) a = -c k a
  opp_w : ∀ k, w (opp k) = w k

/-- An opposite table given as an involutive map. -/
def oppOf {q : ℕ} (f : Fin q → Fin q) (h : Function.Involutive f) : Fin q ≃ Fin q :=
  Function.Involutive.toPerm f h

-- table D2Q9 c
def d2q9c : Fin 9 → Fin 2 → ℝ :=
  ![![0, 0], ![1, 0], ![0, 1], ![-1, 0], ![0, -1], ![1, 1], ![-1, 1], ![-1, -1], ![1, -1]]
-- table D2Q9 w
noncomputable def d2q9w : Fin 9 → ℝ := ![4/9, 1/9, 1/9, 1/9, 1/9, 1/36, 1/36, 1/36, 1/36]
-- table D2Q9 opp
def d2q9o : Fin 9 → Fin 9 := ![0, 3, 4, 1, 2, 7, 8, 5, 6]

-- table D3Q19 c
def d3q19c : Fin 19 → Fin 3 → ℝ :=
  ![![0, 0, 0], ![1, 0, 0], ![-1, 0, 0], ![0, 1, 0], ![0, -1, 0], ![0, 0, 1], ![0, 0, -1],
    ![1, 1, 0], ![-1, -1, 0], ![1, -1, 0], ![-1, 1, 0], ![1, 0, 1], ![-1, 0, -1], ![1, 0, -1],
    ![-1, 0, 1], ![0, 1, 1], ![0, -1, -1], ![0, 1, -1], ![0, -1, 1]]
-- table D3Q19 w
noncomputable def d3q19w : Fin 19 → ℝ :=
  ![1/3, 1/18, 1/18, 1/18, 1/18, 1/18, 1/18, 1/36, 1/36, 1/36, 1/36, 1/36, 1/36, 1/36, 1/36,
    1/36, 1/36, 1/36, 1/36]
-- table D3Q19 opp
def d3q19o : Fin 19 → Fin 19 := ![0, 2, 1, 4, 3, 6, 5, 8, 7, 10, 9, 12, 11, 14, 13, 16, 15, 18, 17]

-- table D2Q5 c
def d2q5c : Fin 5 → Fin 2 → ℝ := ![![0, 0], ![1, 0], ![0, 1], ![-1, 0], ![0, -1]]
-- table D2Q5 w
noncomputable def d2q5w : Fin 5 → ℝ := ![1/3, 1/6, 1/6, 1/6, 1/6]
-- table D2Q5 opp
def d2q5o : Fin 5 → Fin 5 := ![0, 3, 4, 1, 2]

-- table D3Q7 c
def d3q7c : Fin 7 → Fin 3 → ℝ :=
  ![![0, 0, 0], ![1, 0, 0], ![-1, 0, 0], ![0, 1, 0], ![0, -1, 0], ![0, 0, 1], ![0, 0, -1]]
-- table D3Q7 w
noncomputable def d3q7w : Fin 7 → ℝ := ![1/4, 1/8, 1/8, 1/8, 1/8, 1/8, 1/8]
-- table D3Q7 opp
def d3q7o : Fin 7 → Fin 7 := ![0, 2, 1, 4, 3, 6, 5]

theorem d2q9o_inv : Function.Involutive d2q9o := by unfold Function.Involutive; decide
theorem d3q19o_inv : Function.Involutive d3q19o := by unfold Function.Involutive; decide
theorem d2q5o_inv : Function.Involutive d2q5o := by unfold Function.Involutive; decide
theorem d3q7o_inv : Function.Involutive d3q7o := by unfold Function.Involutive; decide

theorem d2q9 : LatticeSet d2q9w d2q9c (1/3) (oppOf d2q9o d2q9o_inv) where
  sum_w := by norm_num [Fin.sum_univ_succ, d2q9w]
  first := by intro i; fin_cases i <;> norm_num [Fin.sum_univ_succ, d2q9w, d2q9c]
  second := by
    intro i j; fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d2q9w, d2q9c]
  third := by
    intro a i j
    fin_cases a <;> fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d2q9w, d2q9c]
  opp_c := by
    intro k a; fin_cases k <;> fin_cases a <;> simp [oppOf, Function.Involutive.toPerm, d2q9o, d2q9c]
  opp_w := by intro k; fin_cases k <;> simp [oppOf, Function.Involutive.toPerm, d2q9o, d2q9w]

theorem d3q19 : LatticeSet d3q19w d3q19c (1/3) (oppOf d3q19o d3q19o_inv) where
  sum_w := by norm_num [Fin.sum_univ_succ, d3q19w]
  first := by intro i; fin_cases i <;> norm_num [Fin.sum_univ_succ, d3q19w, d3q19c]
  second := by
    intro i j; fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d3q19w, d3q19c]
  third := by
    intro a i j
    fin_cases a <;> fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d3q19w, d3q19c]
  opp_c := by
    intro k a; fin_cases k <;> fin_cases a <;> simp [oppOf, Function.Involutive.toPerm, d3q19o, d3q19c]
  opp_w := by intro k; fin_cases k <;> simp [oppOf, Function.Involutive.toPerm, d3q19o, d3q19w]

theorem d2q5 : LatticeSet d2q5w d2q5c (1/3) (oppOf d2q5o d2q5o_inv) where
  sum_w := by norm_num [Fin.sum_univ_succ, d2q5w]
  first := by intro i; fin_cases i <;> norm_num [Fin.sum_univ_succ, d2q5w, d2q5c]
  second := by
    intro i j; fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d2q5w, d2q5c]
  third := by
    intro a i j
    fin_cases a <;> fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d2q5w, d2q5c]
  opp_c := by
    intro k a; fin_cases k <;> fin_cases a <;> simp [oppOf, Function.Involutive.toPerm, d2q5o, d2q5c]
  opp_w := by intro k; fin_cases k <;> simp [oppOf, Function.Involutive.toPerm, d2q5o, d2q5w]

theorem d3q7 : LatticeSet d3q7w d3q7c (1/4) (oppOf d3q7o d3q7o_inv) where
  sum_w := by norm_num [Fin.sum_univ_succ, d3q7w]
  first := by intro i; fin_cases i <;> norm_num [Fin.sum_univ_succ, d3q7w, d3q7c]
  second := by
    intro i j; fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d3q7w, d3q7c]
  third := by
    intro a i j
    fin_cases a <;> fin_cases i <;> fin_cases j <;> norm_num [Fin.sum_univ_succ, d3q7w, d3q7c]
  opp_c := by
    intro k a; fin_cases k <;> fin_cases a <;> simp [oppOf, Function.Involutive.toPerm, d3q7o, d3q7c]
  opp_w := by intro k; fin_cases k <;> simp [oppOf, Function.Involutive.toPerm, d3q7o, d3q7w]

/-- The sound speed is part of the table: D3Q7's weights give `cs2 = 1/4`, so the flow sets'
`1/3` fails its second moment. -/
theorem d3q7_not_third :
    ¬ LatticeSet d3q7w d3q7c (1/3) (oppOf d3q7o d3q7o_inv) := by
  intro h
  have h00 := h.second 0 0
  norm_num [Fin.sum_univ_succ, d3q7w, d3q7c] at h00

/-- Guo forcing on a table with the lattice moments: mass kept, exactly `g` of momentum added. -/
theorem guo_step_of {q d : ℕ} {w : Fin q → ℝ} {c : Fin q → Fin d → ℝ} {cs2 : ℝ}
    {opp : Fin q ≃ Fin q} (h : LatticeSet w c cs2 opp) (hcs : cs2 ≠ 0) (ωp ωm : ℝ)
    (f : Fin q → ℝ) (g : Fin d → ℝ) (hρ : ∑ k, f k ≠ 0) :
    let ρ := ∑ k, f k
    let m : Fin d → ℝ := fun a => ∑ k, c k a * f k
    let u : Fin d → ℝ := fun a => (m a + g a / 2) / ρ
    (∑ k, Force.forcedTRT ωp ωm opp f (Force.feq w c cs2 ρ u) (Force.guo w c cs2 u g) k = ρ) ∧
      ∀ a, ∑ k, c k a *
        Force.forcedTRT ωp ωm opp f (Force.feq w c cs2 ρ u) (Force.guo w c cs2 u g) k = m a + g a :=
  Force.guo_step w c cs2 ωp ωm opp h.sum_w h.first h.second h.third h.opp_c hcs f g hρ

theorem d2q9_guo_step (ωp ωm : ℝ) (f : Fin 9 → ℝ) (g : Fin 2 → ℝ) (hρ : ∑ k, f k ≠ 0) :
    let ρ := ∑ k, f k
    let m : Fin 2 → ℝ := fun a => ∑ k, d2q9c k a * f k
    let u : Fin 2 → ℝ := fun a => (m a + g a / 2) / ρ
    (∑ k, Force.forcedTRT ωp ωm (oppOf d2q9o d2q9o_inv) f (Force.feq d2q9w d2q9c (1/3) ρ u)
        (Force.guo d2q9w d2q9c (1/3) u g) k = ρ) ∧
      ∀ a, ∑ k, d2q9c k a * Force.forcedTRT ωp ωm (oppOf d2q9o d2q9o_inv) f
        (Force.feq d2q9w d2q9c (1/3) ρ u) (Force.guo d2q9w d2q9c (1/3) u g) k = m a + g a :=
  guo_step_of d2q9 (by norm_num) ωp ωm f g hρ

theorem d3q19_guo_step (ωp ωm : ℝ) (f : Fin 19 → ℝ) (g : Fin 3 → ℝ) (hρ : ∑ k, f k ≠ 0) :
    let ρ := ∑ k, f k
    let m : Fin 3 → ℝ := fun a => ∑ k, d3q19c k a * f k
    let u : Fin 3 → ℝ := fun a => (m a + g a / 2) / ρ
    (∑ k, Force.forcedTRT ωp ωm (oppOf d3q19o d3q19o_inv) f (Force.feq d3q19w d3q19c (1/3) ρ u)
        (Force.guo d3q19w d3q19c (1/3) u g) k = ρ) ∧
      ∀ a, ∑ k, d3q19c k a * Force.forcedTRT ωp ωm (oppOf d3q19o d3q19o_inv) f
        (Force.feq d3q19w d3q19c (1/3) ρ u) (Force.guo d3q19w d3q19c (1/3) u g) k = m a + g a :=
  guo_step_of d3q19 (by norm_num) ωp ωm f g hρ

theorem d2q5_advEq_moment (v : ℝ) (u : Fin 2 → ℝ) (a : Fin 2) :
    ∑ k, d2q5c k a * Advect.advEq d2q5w d2q5c (1/3) v u k = v * u a :=
  Advect.advEq_moment d2q5w d2q5c (1/3) d2q5.first d2q5.second (by norm_num) v u a

theorem d3q7_advEq_moment (v : ℝ) (u : Fin 3 → ℝ) (a : Fin 3) :
    ∑ k, d3q7c k a * Advect.advEq d3q7w d3q7c (1/4) v u k = v * u a :=
  Advect.advEq_moment d3q7w d3q7c (1/4) d3q7.first d3q7.second (by norm_num) v u a

end Trech.Methods.VelocitySets
