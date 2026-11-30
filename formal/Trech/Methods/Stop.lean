module

public import Mathlib.Order.Basic
public import Mathlib.Data.Nat.Basic

/-!
# The lattice's stop on a nonphysical cell

Role: `method_property`. `advanceLattice` in `src/core/LatticeKinetic.cpp` runs up to `n` steps.
Each step checks every cell (positive density, finite momentum) while it collides into the
scratch array `post`, and streams into the populations only after every cell has passed, so a
step either completes or leaves the populations untouched: a partial step `S → Option S`. At the
first failing step the loop stops and reports `nonphysical`. These theorems state what the
caller then holds; they name no material.

* `run`: `k` steps that must all complete.
* `advance`: the loop, returning the state and the count of completed steps (`steps`).
* `advance_count_le`: at most `n` steps complete.
* `advance_state`: the state returned is exactly the state after the counted steps, so a stop
  leaves the populations of the last completed step.
* `advance_stopped`: when fewer than `n` steps complete, the next step fails from that state;
  `advance_resume_stopped`: resuming a stopped advance completes nothing and changes nothing.
* `advance_full_iff`: all `n` steps complete exactly when `n` steps can run from the start.
* `advance_add`: a completed advance of `n` steps followed by `m` more is one advance of `n + m`,
  counts added, so splitting a block of steps across calls changes nothing.

Not stated here: the scratch arrays (`post`, `rho`, `ux`, `uy`, `uz`) of the failing step are
partly overwritten, so after a stop they are not the last completed step's values; the
conformance test measures that.

Classic implementation (the running path): `src/core/LatticeKinetic.cpp` (`advanceLattice`).

Conformance: `tests/test_formal_laws.cpp` (`stopPairs`) drives a coupled D2Q9/D2Q5 box to a
nonphysical cell and replays the counted steps.
-/

@[expose] public section

namespace Trech.Methods.Stop

variable {S : Type*}

/-- `k` steps from `s`, each of which must complete. -/
def run (step : S → Option S) : ℕ → S → Option S
  | 0, s => some s
  | k + 1, s => (step s).bind (run step k)

/-- Up to `n` steps; stops at the first failing step, keeping the state it started from.
Returns the state and the number of completed steps. -/
def advance (step : S → Option S) : ℕ → S → S × ℕ
  | 0, s => (s, 0)
  | n + 1, s =>
    match step s with
    | none => (s, 0)
    | some s' => ((advance step n s').1, (advance step n s').2 + 1)

theorem advance_count_le (step : S → Option S) (n : ℕ) (s : S) :
    (advance step n s).2 ≤ n := by
  induction n generalizing s with
  | zero => simp [advance]
  | succ n ih =>
    cases h : step s with
    | none => simp [advance, h]
    | some s' => simpa [advance, h] using ih s'

theorem advance_state (step : S → Option S) (n : ℕ) (s : S) :
    run step (advance step n s).2 s = some (advance step n s).1 := by
  induction n generalizing s with
  | zero => simp [advance, run]
  | succ n ih =>
    cases h : step s with
    | none => simp [advance, h, run]
    | some s' => simpa [advance, h, run] using ih s'

theorem advance_stopped (step : S → Option S) (n : ℕ) (s : S)
    (hstop : (advance step n s).2 < n) : step (advance step n s).1 = none := by
  induction n generalizing s with
  | zero => simp [advance] at hstop
  | succ n ih =>
    cases h : step s with
    | none => simp [advance, h]
    | some s' =>
      simp only [advance, h] at hstop ⊢
      exact ih s' (by omega)

theorem advance_resume_stopped (step : S → Option S) (n m : ℕ) (s : S)
    (hstop : (advance step n s).2 < n) :
    advance step m (advance step n s).1 = ((advance step n s).1, 0) := by
  cases m with
  | zero => rfl
  | succ m => simp [advance, advance_stopped step n s hstop]

theorem advance_full_iff (step : S → Option S) (n : ℕ) (s : S) :
    (advance step n s).2 = n ↔ ∃ t, run step n s = some t := by
  induction n generalizing s with
  | zero => simp [advance, run]
  | succ n ih =>
    cases h : step s with
    | none => simp [advance, h, run]
    | some s' => simpa [advance, h, run] using ih s'

theorem advance_add (step : S → Option S) (n m : ℕ) (s : S)
    (hfull : (advance step n s).2 = n) :
    advance step (n + m) s =
      ((advance step m (advance step n s).1).1, (advance step m (advance step n s).1).2 + n) := by
  induction n generalizing s with
  | zero => simp [advance]
  | succ n ih =>
    cases h : step s with
    | none => simp [advance, h] at hfull
    | some s' =>
      simp only [advance, h] at hfull
      have hn : (advance step n s').2 = n := by omega
      rw [show n + 1 + m = (n + m) + 1 by omega]
      simp only [advance, h, ih s' hn]
      refine Prod.ext rfl ?_
      simp only
      omega

end Trech.Methods.Stop
