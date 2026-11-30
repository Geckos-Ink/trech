module

public import Mathlib.Algebra.BigOperators.Group.Finset.Basic
public import Mathlib.Data.Matrix.Mul
public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Force
import Mathlib.Tactic.Ring
import Mathlib.Tactic.Linarith

/-!
# Moving walls of the flow lattice (Ladd bounce-back)

Role: `method_property`. A flow lattice built with a wall velocity (`LatticeSpec::wallVelocity`
in `src/core/LatticeContinuum.cpp`) streams each wall link `l` of direction `q` by bouncing the
cell's own opposite population back and adding `d_l · ρ`, with
`d_l = 2 w_q (c_q · u_w) / cs2` for the wall velocity `u_w` at the solid node the link points
from and `ρ` the cell's density (`flowStep` in `src/core/LatticeKinetic.cpp`). A resting wall has
`d = 0` and is plain bounce-back.

* `streamWall_sum`: after streaming, the total equals the post-collision total plus the wall
  terms summed over the wall links only, so moving walls are the only place mass can enter.
* `tangential_wall_no_mass`: when a cell's wall links are closed under a reflection that keeps
  the weights and flips `c · u_w` (a flat wall moving along itself), its wall terms sum to zero:
  a tangential wall exchanges momentum and no mass.
* `feq_odd_part`: the second-order equilibrium's odd part is exactly the wall term,
  `feq_q − feq_opp(q) = 2 w_q ρ (c_q · u) / cs2`.
* `wall_fixed`: a wall link whose outgoing population is the equilibrium at the wall velocity
  returns the equilibrium of its own direction, so a fluid moving with its walls stays put.
* `moving_wall_exchanges_example`: a nonzero wall term changes the total, so mass conservation
  (`Trech.Methods.Lattice`) does not hold on a lattice with walls moving into the fluid.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`flowStep`, the wall
term), with the wall links and terms built in `src/core/LatticeContinuum.cpp`.

Conformance: `tests/test_formal_laws.cpp` (`movingWallPairs`) drives the classic kernel on a
D2Q9 lid-driven box and a Couette channel.
-/

@[expose] public section

open Finset

namespace Trech.Methods.MovingWall

/-- Pull streaming with a wall term added on wall links. -/
noncomputable def streamWall {L : Type*} (src : L ≃ L) (wall : L → Bool) (d post : L → ℝ)
    (l : L) : ℝ :=
  post (src l) + if wall l = true then d l else 0

theorem streamWall_sum {L : Type*} [Fintype L] (src : L ≃ L) (wall : L → Bool)
    (d post : L → ℝ) :
    ∑ l, streamWall src wall d post l =
      ∑ l, post l + ∑ l ∈ univ.filter (fun l => wall l = true), d l := by
  unfold streamWall
  rw [Finset.sum_add_distrib, Equiv.sum_comp src post, Finset.sum_filter]

/-- A cell's wall links `S`, closed under an involutive reflection `σ` that negates the wall
terms, exchange no mass. -/
theorem tangential_wall_no_mass {Q : Type*} (S : Finset Q) (σ : Q → Q) (d : Q → ℝ)
    (hS : ∀ q ∈ S, σ q ∈ S) (hσ : ∀ q, σ (σ q) = q) (hd : ∀ q, d (σ q) = -d q) :
    ∑ q ∈ S, d q = 0 := by
  refine Finset.sum_involution (fun q _ => σ q) (fun q _ => by rw [hd]; ring) ?_
    (fun q hq => hS q hq) (fun q _ => hσ q)
  intro q _ hne hfix
  apply hne
  have := hd q
  rw [hfix] at this
  linarith

variable {Q : Type*} {D : Type*} [Fintype D]

theorem feq_odd_part (w : Q → ℝ) (c : Q → D → ℝ) (cs2 ρ : ℝ) (u : D → ℝ) (opp : Q ≃ Q)
    (hc : ∀ k, c (opp k) = -c k) (hw : ∀ k, w (opp k) = w k) (k : Q) :
    Trech.Methods.Force.feq w c cs2 ρ u k =
      Trech.Methods.Force.feq w c cs2 ρ u (opp k) + 2 * w k * ρ * (c k ⬝ᵥ u) / cs2 := by
  unfold Trech.Methods.Force.feq
  rw [hc k, hw k, neg_dotProduct]
  ring

theorem wall_fixed (w : Q → ℝ) (c : Q → D → ℝ) (cs2 ρ : ℝ) (u : D → ℝ) (opp : Q ≃ Q)
    (hc : ∀ k, c (opp k) = -c k) (hw : ∀ k, w (opp k) = w k) (k : Q) :
    Trech.Methods.Force.feq w c cs2 ρ u (opp k) + (2 * w k * (c k ⬝ᵥ u) / cs2) * ρ =
      Trech.Methods.Force.feq w c cs2 ρ u k := by
  rw [feq_odd_part w c cs2 ρ u opp hc hw k]
  ring

theorem moving_wall_exchanges_example :
    ∑ l : Unit, streamWall (Equiv.refl Unit) (fun _ => true) (fun _ => 1) (fun _ => 0) l ≠
      ∑ l : Unit, (fun _ => (0 : ℝ)) l := by
  simp [streamWall]

end Trech.Methods.MovingWall
