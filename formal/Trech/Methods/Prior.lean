module

public import Mathlib.Data.Finset.Card
public import Mathlib.Order.Basic
public import Mathlib.Data.Finset.Max

/-!
# The arbiter's median prior

Role: `method_property`. Before evidence distinguishes the methods (and, in a restored arbiter,
where every method's error law is remote), `MethodArbiter` in `src/ml/MethodArbiter.cpp` selects
per element the lower median of the candidates' distinct predictions: it sorts them, merges equal
values into one vote, and takes index `(n − 1) / 2`. These theorems describe that prior over any
linear order, through the *rank* of a value (how many distinct predictions lie strictly below it);
they name no method or material.

* `rank_lt_rank`: rank is strictly increasing over the values, so `lowerMedian_unique`: at most
  one value has the median's rank `(n − 1) / 2`, and the prior is well defined.
* `lowerMedian_mem`, `lowerMedian_within`: the prior is one of the candidates' predictions, so it
  lies between their smallest and largest.
* `rank_insert`: one more candidate with a new value `y` raises a value's rank by one exactly
  when `y` lies below it.
* `newMedian_rank_near`: so the new prior is the old one or one of its two neighbours in the new
  order: one more candidate moves the prior by at most one order statistic.
* `median_stays_iff`: the old prior stays exactly when `y` lies below it and the old count is
  even, or above it and the old count is odd.
* `moves_without_selection`: the prior can move to an old neighbour, so a new candidate changes
  the selection without being selected. With predictions {1, 2, 4} the prior is 2; adding 0
  makes it 1. This is how an offline field surrogate lowered the arbitrated error while selected
  for 0.2 % of cells (`trech_field_evolution_surrogate`).

Mathlib supplies the counting (`Finset.filter_insert`, `Finset.card_insert_of_notMem`,
`Finset.card_lt_card`); it has no order-statistic median (its `median` is a simplex's).

Classic implementation (the running path): `src/ml/MethodArbiter.cpp` (the `candidate_median`
policy in `MethodArbiter::step`).

Conformance: `tests/test_formal_laws.cpp` (`priorPairs`) runs fresh arbiters on random distinct
predictions, with and without one more candidate, and checks the selected value's rank and when
it stays.
-/

@[expose] public section

open Finset

namespace Trech.Methods.Prior

variable {α : Type*} [LinearOrder α]

/-- The number of distinct predictions strictly below `x`. -/
def rank (s : Finset α) (x : α) : ℕ := #(s.filter (· < x))

/-- `m` is the lower median of the distinct predictions `s`: index `(n − 1) / 2` when sorted. -/
def IsLowerMedian (s : Finset α) (m : α) : Prop := m ∈ s ∧ rank s m = (#s - 1) / 2

theorem rank_lt_rank {s : Finset α} {x y : α} (hx : x ∈ s) (hxy : x < y) :
    rank s x < rank s y := by
  unfold rank
  apply Finset.card_lt_card
  rw [Finset.ssubset_iff_of_subset]
  · exact ⟨x, by simp [hx, hxy], by simp⟩
  · intro z hz
    simp only [Finset.mem_filter] at hz ⊢
    exact ⟨hz.1, hz.2.trans hxy⟩

theorem lowerMedian_unique {s : Finset α} {m m' : α} (h : IsLowerMedian s m)
    (h' : IsLowerMedian s m') : m = m' := by
  have e := h.2
  have e' := h'.2
  rcases lt_trichotomy m m' with hlt | heq | hgt
  · have := rank_lt_rank h.1 hlt
    omega
  · exact heq
  · have := rank_lt_rank h'.1 hgt
    omega

theorem lowerMedian_mem {s : Finset α} {m : α} (h : IsLowerMedian s m) : m ∈ s := h.1

theorem lowerMedian_within {s : Finset α} {m : α} (h : IsLowerMedian s m) :
    s.min' ⟨m, h.1⟩ ≤ m ∧ m ≤ s.max' ⟨m, h.1⟩ :=
  ⟨Finset.min'_le s m h.1, Finset.le_max' s m h.1⟩

theorem rank_insert {s : Finset α} {y : α} (hy : y ∉ s) (x : α) :
    rank (insert y s) x = rank s x + if y < x then 1 else 0 := by
  unfold rank
  rw [Finset.filter_insert]
  split_ifs with h
  · rw [Finset.card_insert_of_notMem (by simp [hy])]
  · rfl

theorem newMedian_rank_near {s : Finset α} {m m' y : α} (hm : IsLowerMedian s m) (hy : y ∉ s)
    (hm' : IsLowerMedian (insert y s) m') :
    rank (insert y s) m' ≤ rank (insert y s) m + 1 ∧
      rank (insert y s) m ≤ rank (insert y s) m' + 1 := by
  have hcard : #(insert y s) = #s + 1 := Finset.card_insert_of_notMem hy
  have hpos : 0 < #s := Finset.card_pos.mpr ⟨m, hm.1⟩
  have hr := rank_insert hy m
  have h1 := hm.2
  have h2 := hm'.2
  rw [hcard] at h2
  split_ifs at hr <;> omega

theorem median_stays_iff {s : Finset α} {m y : α} (hm : IsLowerMedian s m) (hy : y ∉ s) :
    IsLowerMedian (insert y s) m ↔ (y < m ↔ #s % 2 = 0) := by
  have hcard : #(insert y s) = #s + 1 := Finset.card_insert_of_notMem hy
  have hpos : 0 < #s := Finset.card_pos.mpr ⟨m, hm.1⟩
  have hr := rank_insert hy m
  have h1 := hm.2
  have hmem : m ∈ insert y s := Finset.mem_insert_of_mem hm.1
  unfold IsLowerMedian
  rw [hcard]
  constructor
  · rintro ⟨-, h⟩
    split_ifs at hr with hlt
    · exact ⟨fun _ => by omega, fun _ => hlt⟩
    · exact ⟨fun h' => absurd h' hlt, fun _ => by omega⟩
  · intro hiff
    refine ⟨hmem, ?_⟩
    split_ifs at hr with hlt
    · have := hiff.mp hlt
      omega
    · have : ¬ #s % 2 = 0 := fun h' => hlt (hiff.mpr h')
      omega

theorem moves_without_selection :
    IsLowerMedian ({1, 2, 4} : Finset ℕ) 2 ∧ IsLowerMedian (insert 0 {1, 2, 4} : Finset ℕ) 1 := by
  unfold IsLowerMedian rank
  decide

end Trech.Methods.Prior
