module

public import Mathlib.Algebra.BigOperators.Group.Finset.Basic
public import Mathlib.Basic.Real.Basic
import Mathlib.Algebra.Order.BigOperators.Group.Finset

/-!
# Reaction enthalpy accounting of process bindings (`energy_balance` on `react`)

Role: `invariant`. These theorems state what the accounting contract of a process binding
guarantees; they say nothing about which reaction fires or how fast.

Classic implementation (the running path): `energyAudit`, `reactionEnergy` and
`energyResidual` in `js/trech_process_operators.js`. A `react` binding declares an enthalpy per
firing for every channel. The engine fires at most one channel per element. Since 2026-12-09 it
names that channel (`ctx.react` `report_channels` → `elementChannels`), and the binding books
the named channel's enthalpy after checking that the element changed by exactly its delta. An
engine that names no channel falls back to identification: the first declared channel whose
integer delta equals the element's change. That fallback refuses, at the step, a change shared
by two channels with different enthalpies. Bind refuses a channel that changes nothing. A
thermal binding whose `energy_balance.source` is a per-element aux power `-absorbed / dt`
accepts its step when `|ΔH_i - source_i · dt| ≤ tol_i`.

* `identify_enthalpy`: when the channels sharing a fired channel's delta share its enthalpy
  (the fallback's step rule), the channel found from that delta carries the fired channel's
  enthalpy. So the fallback books what the named path books, and the booked energy does not
  depend on which of two indistinguishable channels the engine drew.
* `identify_none`: under bind's no-op rule, an unchanged element matches no channel and is
  booked zero energy.
* `coupled_element`: a thermal step accepted against the reaction heat of an element keeps that
  element's total energy (chemical plus thermal) within its tolerance.
* `coupled_total`: summed over the population, the total energy change of a coupled reaction and
  thermal step is within the sum of the tolerances (Mathlib's `Finset.abs_sum_le_sum_abs`).
* `element_budget_total`: element-scope budget acceptance (absorbed at most supplied plus
  tolerance in every element) implies the population budget with the summed tolerance.
* `net_eq_uptake_sub_released`: the reported net absorbed energy is the uptake of endothermic
  elements minus the heat released by exothermic ones (Mathlib's `max_zero_sub_eq_self`).

Over the reals; the classic code sums doubles, so conformance in `tests/test_formal_laws.cpp`
compares with a stated relative tolerance.
-/

@[expose] public section

open Finset

namespace Trech.Methods.ReactionEnergy

variable {C D ι : Type*} [DecidableEq D]

/-- The channel the classic code books for an observed change `d`: the first declared channel
whose delta equals it. -/
def identify (channels : List C) (delta : C → D) (d : D) : Option C :=
  channels.find? (fun c => decide (delta c = d))

/-- If channels with equal deltas share an enthalpy, the channel identified from a fired
channel's delta has the fired channel's enthalpy. -/
theorem identify_enthalpy (channels : List C) (delta : C → D) (h : C → ℝ)
    (shared : ∀ a ∈ channels, ∀ b ∈ channels, delta a = delta b → h a = h b)
    {c : C} (hc : c ∈ channels) :
    ∃ c', identify channels delta (delta c) = some c' ∧ h c' = h c := by
  have hsome : (identify channels delta (delta c)).isSome := by
    unfold identify
    rw [List.find?_isSome]
    exact ⟨c, hc, by simp⟩
  obtain ⟨c', hfind⟩ := Option.isSome_iff_exists.mp hsome
  refine ⟨c', hfind, ?_⟩
  have hmem := List.mem_of_find?_eq_some hfind
  have hp := List.find?_some hfind
  simp only [decide_eq_true_eq] at hp
  exact shared c' hmem c hc hp

/-- If no declared channel has a zero delta, an unchanged element matches no channel. -/
theorem identify_none [Zero D] (channels : List C) (delta : C → D)
    (nonzero : ∀ c ∈ channels, delta c ≠ 0) :
    identify channels delta 0 = none := by
  unfold identify
  rw [List.find?_eq_none]
  intro c hc
  simpa using nonzero c hc

/-- A thermal step accepted against an element's reaction heat (`source · dt = -absorbed`)
keeps that element's chemical plus thermal energy within its tolerance. -/
theorem coupled_element (absorbed thermal tol : ℝ) (accepted : |thermal - -absorbed| ≤ tol) :
    |absorbed + thermal| ≤ tol := by
  rwa [sub_neg_eq_add, add_comm] at accepted

/-- Over the population, a coupled reaction and thermal step changes the total energy by at
most the sum of the element tolerances. -/
theorem coupled_total (s : Finset ι) (absorbed thermal tol : ι → ℝ)
    (accepted : ∀ i ∈ s, |thermal i - -absorbed i| ≤ tol i) :
    |∑ i ∈ s, (absorbed i + thermal i)| ≤ ∑ i ∈ s, tol i :=
  (Finset.abs_sum_le_sum_abs _ _).trans
    (Finset.sum_le_sum fun i hi => coupled_element _ _ _ (accepted i hi))

/-- Element-scope budget acceptance implies the population budget with the summed tolerance. -/
theorem element_budget_total (s : Finset ι) (absorbed supplied tol : ι → ℝ)
    (accepted : ∀ i ∈ s, absorbed i - supplied i ≤ tol i) :
    ∑ i ∈ s, absorbed i - ∑ i ∈ s, supplied i ≤ ∑ i ∈ s, tol i := by
  rw [← Finset.sum_sub_distrib]
  exact Finset.sum_le_sum accepted

/-- The net absorbed energy is the endothermic uptake minus the exothermic release. -/
theorem net_eq_uptake_sub_released (s : Finset ι) (absorbed : ι → ℝ) :
    ∑ i ∈ s, absorbed i = ∑ i ∈ s, max (absorbed i) 0 - ∑ i ∈ s, max (-absorbed i) 0 := by
  rw [← Finset.sum_sub_distrib]
  exact Finset.sum_congr rfl fun i _ => (max_zero_sub_eq_self (absorbed i)).symm

end Trech.Methods.ReactionEnergy
