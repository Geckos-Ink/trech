module

public import Mathlib.Basic.Real.Basic
public import Trech.Methods.Advect
import Mathlib.Tactic.Ring

/-!
# Step order of the convective coupling

Role: `method_property`. One step of `advanceLattice` in `src/core/LatticeKinetic.cpp` with a
scalar lattice first sums each cell's scalar (`scalarValues`), builds the body force from those
values, runs the flow step, which records the half-step velocity `(m + g/2) / ρ` of the flow's
*start-of-step* populations in `ux`/`uy`/`uz`, and then runs the scalar step with that recorded
velocity. Neither update reads the other's result, so the coupled step is the simultaneous
(Jacobi) update of the pair. These theorems state that and what the other splitting would change;
they name no material.

* `coupled`: the step `(f, g) ↦ (Φ f g, Ψ g (vel f g))`, with `Φ` the forced flow step (reading
  the scalar through its force), `vel` the recorded velocity and `Ψ` the scalar step.
* `flowFirst_eq`, `scalarFirst_eq`: running the flow step first (stashing the velocity, as the
  kernel does) or the scalar step first (stashing the scalar values) gives the same step, so the
  order of the two sub-steps is not a modelling choice.
* `gaussSeidel`, `gaussSeidel_differs_example`: a scalar step that reads the velocity of the
  already-advanced flow is a different scheme in general.
* `flux_velocity_sensitivity`: through the scalar collision (`Trech.Methods.Advect.scalarTRT_flux`),
  reading velocity `u'` instead of `u` changes a cell's flux leaving the collision by exactly
  `ω₋ v (u'_a − u_a)`.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`advanceLattice`).

Conformance: `tests/test_formal_laws.cpp` (`splittingPairs`) rebuilds one coupled step from a
flow-only step with the start-of-step forces and a scalar-only step with the recorded velocity.
-/

@[expose] public section

namespace Trech.Methods.Splitting

variable {F G V : Type*}

/-- One coupled step: both updates read the start-of-step pair. -/
def coupled (Φ : F → G → F) (vel : F → G → V) (Ψ : G → V → G) (s : F × G) : F × G :=
  (Φ s.1 s.2, Ψ s.2 (vel s.1 s.2))

/-- The flow step first, with the velocity it records stashed for the scalar step. -/
def flowFirst (Φ : F → G → F) (vel : F → G → V) (Ψ : G → V → G) (s : F × G) : F × G :=
  let u := vel s.1 s.2
  let f' := Φ s.1 s.2
  (f', Ψ s.2 u)

/-- The scalar step first, with the start-of-step scalar stashed for the flow's force. -/
def scalarFirst (Φ : F → G → F) (vel : F → G → V) (Ψ : G → V → G) (s : F × G) : F × G :=
  let g0 := s.2
  let g' := Ψ s.2 (vel s.1 g0)
  (Φ s.1 g0, g')

theorem flowFirst_eq (Φ : F → G → F) (vel : F → G → V) (Ψ : G → V → G) (s : F × G) :
    flowFirst Φ vel Ψ s = coupled Φ vel Ψ s := rfl

theorem scalarFirst_eq (Φ : F → G → F) (vel : F → G → V) (Ψ : G → V → G) (s : F × G) :
    scalarFirst Φ vel Ψ s = coupled Φ vel Ψ s := rfl

/-- The sequential alternative: the scalar step reads the velocity of the advanced flow. -/
def gaussSeidel (Φ : F → G → F) (vel : F → G → V) (Ψ : G → V → G) (s : F × G) : F × G :=
  (Φ s.1 s.2, Ψ s.2 (vel (Φ s.1 s.2) s.2))

theorem gaussSeidel_differs_example :
    gaussSeidel (fun f _ => f + 1) (fun f _ => f) (fun g u => g + u) ((0 : ℝ), (0 : ℝ)) ≠
      coupled (fun f _ => f + 1) (fun f _ => f) (fun g u => g + u) ((0 : ℝ), (0 : ℝ)) := by
  simp [gaussSeidel, coupled]

theorem flux_velocity_sensitivity (ωm J v ua ua' : ℝ) :
    (J - ωm * (J - v * ua')) - (J - ωm * (J - v * ua)) = ωm * v * (ua' - ua) := by ring

end Trech.Methods.Splitting
