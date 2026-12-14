module

public import Mathlib.Data.List.Perm.Basic
public import Trech.Methods.PolicyGate

/-!
# The frozen arbiter: what a restored state can still change

Role: `method_property`. `MethodArbiter::fromState(state, frozen)` (`src/ml/MethodArbiter.cpp`)
restores an exported arbiter. `ctx.evolveField` deploys it frozen (`options.warm_start` with
`frozen: true`): every call still selects a method per element and is graded in the run's
summary, but nothing learns. The error laws, the decayed leader ranking, the log-ratio score,
the two totals and the evidence flag all stay as exported.

An arbiter is modelled as a state `σ`, a choice `select s b` made from the state and the call's
batch `b` (context features, each method's predictions, the output scale and the call's time),
and an update `learn s b r` from the call's batch and its reference `r`. `advance` learns unless
frozen; `run` and `selections` fold a list of graded calls. Every call chooses **before** it
learns (prequential grading), which is the order of `stepUntraced`.

* `selections_append`, `select_before_reference`: in either mode, a call's choice is made from
  the state the earlier calls left and the call's own batch; its own reference never enters it.
* `run_frozen`, `frozen_invariant`, `frozen_gate`: a frozen run leaves the state unchanged, so
  every function of it (the gate `Trech.Methods.PolicyGate.Open`, the leader ranking, the error
  laws) is the restored value on every call. Only new evidence, a learning step, changes them.
* `selections_frozen`: each call's choice is the restored state's choice for that call alone.
  What a frozen arbiter can still change per call is therefore exactly what the call's batch
  carries: the context features (another error domain, a remote law that sends an element to
  the median prior), which methods predict (an abstaining method is skipped, the median is
  taken over the predicting ones), the output scale (the error floor) and the time.
* `selections_frozen_reference_free`: two runs with the same batches choose the same methods,
  whatever their references: held-out grading of a frozen arbiter never leaks into its choice.
* `selections_frozen_perm`, `selections_frozen_history_free`: permuting the calls permutes the
  choices, and a call's choice does not depend on which calls came before it.
* `learning_reference_dependent`: the hypothesis is needed. A learning arbiter (here a score that
  adds each reference and selects while it is positive) chooses differently on a later call
  when only an earlier reference differs.

Classic implementation (the running path): `MethodArbiter::stepUntraced`, `fromState` and the
`frozen` guards in `src/ml/MethodArbiter.cpp` (no score, total, ranking, evidence or learner
update when frozen; `DomainLearner::predict` is `const`), declared with the restore contract in
`include/trech/ml/MethodArbiter.hpp`.

Conformance: `tests/test_formal_laws.cpp` (`frozenArbiterPairs`) trains an arbiter, restores it
frozen on a held-out sequence with swapped accuracies, abstentions and remote contexts, and checks
that its exported state never changes, that each call's choice equals a fresh restore's choice on
that call alone, that changed references and a reversed call order choose the same methods per
call, and that a learning restore given the changed references chooses differently (the negative
control).

Mathlib has no statement about frozen online learners; the proofs use `List.Perm.map` and
`List.map_map` and induction on the call list.
-/

@[expose] public section

namespace Trech.Methods.Frozen

/-- An arbiter: a choice from the state and the call's batch, and an update from the call's batch
and reference. -/
structure Arbiter (σ β ρ γ : Type*) where
  select : σ → β → γ
  learn : σ → β → ρ → σ

variable {σ β ρ γ : Type*} (A : Arbiter σ β ρ γ)

/-- One call's state update: learn unless frozen. -/
def advance (frozen : Bool) (s : σ) (b : β) (r : ρ) : σ :=
  if frozen then s else A.learn s b r

/-- The state after a list of graded calls. -/
def run (frozen : Bool) : σ → List (β × ρ) → σ
  | s, [] => s
  | s, c :: cs => run frozen (advance A frozen s c.1 c.2) cs

/-- The choices of a list of graded calls: each call chooses, then learns. -/
def selections (frozen : Bool) : σ → List (β × ρ) → List γ
  | _, [] => []
  | s, c :: cs => A.select s c.1 :: selections frozen (advance A frozen s c.1 c.2) cs

/-- Choices over two consecutive runs: the second starts from the state the first left. -/
theorem selections_append (frozen : Bool) (s : σ) (xs ys : List (β × ρ)) :
    selections A frozen s (xs ++ ys) =
      selections A frozen s xs ++ selections A frozen (run A frozen s xs) ys := by
  induction xs generalizing s with
  | nil => rfl
  | cons c cs ih => simp [selections, run, ih]

/-- Prequential: the call after `pre` chooses from the state `pre` left and its own batch; its
reference `c.2` is not an argument of its choice. -/
theorem select_before_reference (frozen : Bool) (s : σ) (pre post : List (β × ρ)) (c : β × ρ) :
    selections A frozen s (pre ++ c :: post) =
      selections A frozen s pre ++
        A.select (run A frozen s pre) c.1 ::
          selections A frozen (advance A frozen (run A frozen s pre) c.1 c.2) post := by
  rw [selections_append]
  rfl

/-- A frozen run leaves the restored state unchanged. -/
theorem run_frozen (s : σ) (cs : List (β × ρ)) : run A true s cs = s := by
  induction cs with
  | nil => rfl
  | cons c cs ih => simpa [run, advance] using ih

/-- Every function of the state (gate, leader ranking, error laws) keeps its restored value. -/
theorem frozen_invariant {α : Type*} (f : σ → α) (s : σ) (cs : List (β × ρ)) :
    f (run A true s cs) = f s := by
  rw [run_frozen]

/-- The policy gate of a frozen arbiter is the restored gate after any run. -/
theorem frozen_gate (score leaderTotal learnedTotal : σ → ℝ) (s : σ) (cs : List (β × ρ)) :
    PolicyGate.Open (score (run A true s cs)) (leaderTotal (run A true s cs))
        (learnedTotal (run A true s cs)) ↔
      PolicyGate.Open (score s) (leaderTotal s) (learnedTotal s) := by
  rw [run_frozen]

/-- Each call of a frozen run chooses what the restored state chooses for that call alone. -/
theorem selections_frozen (s : σ) (cs : List (β × ρ)) :
    selections A true s cs = cs.map fun c => A.select s c.1 := by
  induction cs with
  | nil => rfl
  | cons c cs ih => simpa [selections, advance] using ih

/-- References never change a frozen arbiter's choices. -/
theorem selections_frozen_reference_free (s : σ) {cs cs' : List (β × ρ)}
    (h : cs.map Prod.fst = cs'.map Prod.fst) :
    selections A true s cs = selections A true s cs' := by
  rw [selections_frozen, selections_frozen]
  have hc : (cs.map fun c => A.select s c.1) = (cs.map Prod.fst).map (A.select s) := by
    simp [List.map_map, Function.comp_def]
  have hc' : (cs'.map fun c => A.select s c.1) = (cs'.map Prod.fst).map (A.select s) := by
    simp [List.map_map, Function.comp_def]
  rw [hc, hc', h]

/-- Permuting a frozen arbiter's calls permutes its choices. -/
theorem selections_frozen_perm (s : σ) {cs cs' : List (β × ρ)} (h : cs.Perm cs') :
    (selections A true s cs).Perm (selections A true s cs') := by
  rw [selections_frozen, selections_frozen]
  exact h.map _

/-- A frozen call's choice does not depend on the calls before it. -/
theorem selections_frozen_history_free (s : σ) (pre post : List (β × ρ)) (c : β × ρ) :
    selections A true s (pre ++ c :: post) =
      selections A true s pre ++ A.select s c.1 :: selections A true s post := by
  rw [select_before_reference, run_frozen]
  rfl

/-- A learning arbiter: the score adds each reference; select while it is positive. -/
def scoreArbiter : Arbiter ℤ Unit ℤ Bool where
  select s _ := decide (0 < s)
  learn s _ r := s + r

/-- Learning makes a later choice depend on an earlier reference: two runs differing only in the
first reference choose differently on the second call. -/
theorem learning_reference_dependent :
    selections scoreArbiter false 0 [((), 1), ((), 0)] ≠
      selections scoreArbiter false 0 [((), -1), ((), 0)] := by
  decide

end Trech.Methods.Frozen
