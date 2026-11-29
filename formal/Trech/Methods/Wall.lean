module

public import Mathlib.Algebra.BigOperators.Group.Finset.Basic
public import Mathlib.Data.Fintype.Card
public import Mathlib.Basic.Real.Basic
import Mathlib.Tactic.Ring

/-!
# Dirichlet walls of the scalar lattice (anti-bounce-back)

Role: `method_property`. The `lattice_dirichlet` field method holds a region's declared walls
at their values. `scalarStep` in `src/core/LatticeKinetic.cpp` streams every link by pulling
`post (src l)`; a link `l` marked `anti` (a wall link of a declared wall, built in
`src/core/LatticeContinuum.cpp`) instead takes `-post (src l) + d l`, with `d l = 2 w_q v` for
the link's velocity weight `w_q` and the wall value `v`.

Links are a finite type `L`; `src` is the streaming bijection (wall links pull the cell's own
opposite slot, which keeps it one).

* `streamAnti_sum`: after streaming, the total equals the post-collision total plus, over the
  anti links only, `d l - 2 post (src l)`: the walls are the only place the scalar enters or
  leaves.
* `streamAnti_closed`: when every anti link's outgoing population equals `d l / 2` (the wall's
  equilibrium `w_q v`), the total is conserved.
* `antiBounce_midpoint`: the mean of a wall link's outgoing and returned populations is
  `w_q v`, the equilibrium population at the wall value. This is how the link pins the value
  half way between the cell and the wall.
* `antiBounce_fixed`: a population already at the wall's equilibrium returns unchanged, so a
  field equal to its walls everywhere, at rest, stays put.
* `wall_exchanges_example`: an anti link away from the wall's equilibrium changes the total,
  so the conservation law of `Trech.Methods.Lattice` does not hold on a walled lattice.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`scalarStep`, the
anti-bounce-back stream) with the wall links built in `src/core/LatticeContinuum.cpp`.

Conformance: `tests/test_formal_laws.cpp` (`wallPairs`) drives the classic kernel on a D2Q5
channel between two walls and checks the balance on every step, the midpoint on every wall
link, the fixed point, and the exchange at a wall away from equilibrium.
-/

@[expose] public section

open Finset

namespace Trech.Methods.Wall

variable {L : Type*} [Fintype L]

/-- Streaming with anti-bounce-back links. -/
noncomputable def streamAnti (src : L ≃ L) (anti : L → Bool) (d post : L → ℝ) (l : L) : ℝ :=
  if anti l = true then -post (src l) + d l else post (src l)

theorem streamAnti_sum (src : L ≃ L) (anti : L → Bool) (d post : L → ℝ) :
    ∑ l, streamAnti src anti d post l =
      ∑ l, post l + ∑ l ∈ univ.filter (fun l => anti l = true), (d l - 2 * post (src l)) := by
  have h : ∀ l, streamAnti src anti d post l =
      post (src l) + (if anti l = true then d l - 2 * post (src l) else 0) := by
    intro l
    unfold streamAnti
    split_ifs <;> ring
  rw [Finset.sum_congr rfl (fun l _ => h l), Finset.sum_add_distrib, Equiv.sum_comp src post,
    Finset.sum_filter]

theorem streamAnti_closed (src : L ≃ L) (anti : L → Bool) (d post : L → ℝ)
    (h : ∀ l, anti l = true → post (src l) = d l / 2) :
    ∑ l, streamAnti src anti d post l = ∑ l, post l := by
  rw [streamAnti_sum]
  have hz : ∑ l ∈ univ.filter (fun l => anti l = true), (d l - 2 * post (src l)) = 0 := by
    apply Finset.sum_eq_zero
    intro l hl
    rw [Finset.mem_filter] at hl
    rw [h l hl.2]
    ring
  rw [hz, add_zero]

theorem antiBounce_midpoint (p w v : ℝ) : (p + (-p + 2 * w * v)) / 2 = w * v := by ring

theorem antiBounce_fixed (w v : ℝ) : -(w * v) + 2 * w * v = w * v := by ring

theorem wall_exchanges_example :
    ∑ l : Unit, streamAnti (Equiv.refl Unit) (fun _ => true) (fun _ => 2) (fun _ => 0) l ≠
      ∑ l : Unit, (fun _ => (0 : ℝ)) l := by
  simp [streamAnti]

end Trech.Methods.Wall
