"""Build the next frames' renderer CPU data in worker processes.

Turning a particle frame into drawable geometry (``frame_derivation.derive_frame``: bond and
arrow segments, the fused Gaussian surface, density isosurfaces, material boundaries) is pure
Python and NumPy that holds the GIL. Threads therefore cannot run two derivations at once and
slow the UI thread while they run. Processes can: on 4,000-point fused surfaces (about 0.2 s
each, M1 Pro) two processes derived 1.85 times as many frames per second as one thread and four
processes 3.7 times, while extra threads were slower than one.

* :class:`Deriver` captures the renderer settings of one request. Called, it derives in the
  calling thread (the old path). ``submit(frame)`` sends a copy of the frame to the shared
  process pool and returns a future of the derived entries. Without a pool it returns ``None``.
* :class:`DeriveAhead` gives an in-memory playback (a plain list of frames) the same
  background derivation a streamed :class:`~.playback.FrameSequence` gets from its prefetch.
  The renderer calls :meth:`DeriveAhead.claim` before it shows a frame, and
  :meth:`DeriveAhead.schedule` after.

* :class:`DerivationBudget` bounds the memory held for frames derived ahead (2026-12-16). Every
  background derivation, in a process or on the prefetch thread, reserves its frame's arrays
  (the copy a worker receives) plus the derived size measured on recent frames, and releases it
  once its entries are merged or dropped. A playback that finds the budget full derives fewer
  frames ahead; the first frame in flight is always admitted, so a frame larger than the whole
  budget still derives one at a time.

``TRECH_STUDIO_DERIVE_BUDGET_MB`` sets the budget (default 256 MB; ``0`` means no limit).
``TRECH_STUDIO_DERIVE_PROCESSES`` sets the pool size (``0``: no processes, derive on the
prefetch thread as before). The default is half the CPUs, at least 1 and at most 4. Workers are
started with ``spawn`` and import only this module's NumPy-side dependencies, never wgpu or Qt.
Derived data are display geometry, never physics; a failed or cancelled derivation only means
the renderer builds that piece itself.
"""

from __future__ import annotations

import atexit
import copy
import dataclasses
import multiprocessing
import os
import threading
from concurrent.futures import CancelledError, Future, ProcessPoolExecutor
from concurrent.futures.process import BrokenProcessPool
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np

from .frame_derivation import DerivationSettings, derive_frame
from .playback import ParticleFrame, _prefetch_executor, derive_processes_default, prefetch_frames_default

_POOL: Optional[ProcessPoolExecutor] = None
_POOL_SIZE = 0
_POOL_LOCK = threading.Lock()


def derivation_pool() -> Optional[ProcessPoolExecutor]:
    """The shared derivation process pool, started on first use; ``None`` when disabled."""
    global _POOL, _POOL_SIZE
    size = derive_processes_default()
    with _POOL_LOCK:
        if size <= 0:
            return None
        if _POOL is None or _POOL_SIZE != size:
            if _POOL is not None:
                _POOL.shutdown(wait=False, cancel_futures=True)
            _POOL = ProcessPoolExecutor(max_workers=size, mp_context=multiprocessing.get_context("spawn"))
            _POOL_SIZE = size
        return _POOL


def shutdown_pool() -> None:
    """Stop the worker processes (application exit, tests). A later request starts new ones."""
    global _POOL, _POOL_SIZE
    with _POOL_LOCK:
        pool, _POOL, _POOL_SIZE = _POOL, None, 0
    if pool is not None:
        pool.shutdown(wait=True, cancel_futures=True)


atexit.register(shutdown_pool)


def _detached(frame: ParticleFrame) -> ParticleFrame:
    """A shallow copy with an empty ``derived``: the worker never touches the shown frame's
    dictionary, and nothing already derived is pickled again."""
    clone = copy.copy(frame)
    clone.derived = {}
    return clone


def derive_entries(frame: ParticleFrame, settings: DerivationSettings) -> Dict[Any, Any]:
    """Derive ``frame`` for ``settings`` and return its entries (runs in a worker process)."""
    derive_frame(frame, settings)
    return frame.derived


def merge_derived(frame: ParticleFrame, entries: Dict[Any, Any]) -> int:
    """Add the entries ``frame`` does not hold yet; returns how many were added."""
    added = 0
    for key, value in entries.items():
        if key not in frame.derived:
            frame.derived[key] = value
            added += 1
    return added


class Deriver:
    """``derive_frame`` for one capture of the renderer settings."""

    def __init__(self, settings: DerivationSettings, use_processes: bool = True,
                 budget: Optional[DerivationBudget] = None):
        self.settings = settings
        self.use_processes = use_processes
        self.budget = derivation_budget() if budget is None else budget

    def __call__(self, frame: ParticleFrame) -> None:
        derive_frame(frame, self.settings)

    def submit(self, frame: ParticleFrame) -> Optional[Future]:
        """A future of ``frame``'s derived entries computed in a worker process, or ``None``
        when processes are disabled. A broken pool is replaced on the next request."""
        if not self.use_processes:
            return None
        pool = derivation_pool()
        if pool is None:
            return None
        try:
            return pool.submit(derive_entries, _detached(frame), self.settings)
        except (BrokenProcessPool, RuntimeError):  # a dead worker, or a pool shut down
            shutdown_pool()
            return None

    def submit_local(self, frame: ParticleFrame) -> Future:
        """The same future computed on the shared prefetch thread (no processes)."""
        return _prefetch_executor().submit(derive_entries, _detached(frame), self.settings)


DERIVE_BUDGET_MB = 256
# Derived sizes remembered for the estimate: the largest of the last few, so one small frame
# does not let a run of large ones overshoot.
_RECENT_SIZES = 8


def derive_budget_bytes_default() -> int:
    """``TRECH_STUDIO_DERIVE_BUDGET_MB`` in bytes, else ``DERIVE_BUDGET_MB``; ``0`` means no
    limit. Read on every reservation, so a changed setting applies to the next frame."""
    value = os.environ.get("TRECH_STUDIO_DERIVE_BUDGET_MB")
    megabytes: float = DERIVE_BUDGET_MB
    if value is not None:
        try:
            megabytes = max(0.0, float(value))
        except ValueError:
            pass
    return int(megabytes * 1024 * 1024)


def held_bytes(value: Any, _seen: Optional[set] = None) -> int:
    """Bytes of the NumPy arrays reachable from ``value`` (dicts, sequences, dataclasses and
    plain objects), each array counted once. Derived entries and frames are almost entirely
    arrays (segments, mesh vertices and indices, positions, colours, grids); the Python objects
    around them are not counted."""
    seen = set() if _seen is None else _seen
    if id(value) in seen or value is None or isinstance(value, (str, bytes, int, float, bool)):
        return 0
    seen.add(id(value))
    if isinstance(value, np.ndarray):
        base = value if value.base is None else value.base
        if base is not value and id(base) in seen:
            return 0
        seen.add(id(base))
        return int(base.nbytes if isinstance(base, np.ndarray) else value.nbytes)
    if isinstance(value, dict):
        return sum(held_bytes(k, seen) + held_bytes(v, seen) for k, v in value.items())
    if isinstance(value, (list, tuple, set, frozenset)):
        return sum(held_bytes(item, seen) for item in value)
    if dataclasses.is_dataclass(value):
        return sum(held_bytes(getattr(value, f.name, None), seen) for f in dataclasses.fields(value))
    attributes = getattr(value, "__dict__", None)
    if attributes is not None:
        return held_bytes(attributes, seen)
    slots = getattr(type(value), "__slots__", ())
    return sum(held_bytes(getattr(value, name, None), seen) for name in slots
               if isinstance(name, str))


def frame_input_bytes(frame: ParticleFrame) -> int:
    """The arrays of ``frame`` a worker receives (its detached copy: everything but ``derived``)."""
    return held_bytes(_detached(frame))


class Reservation:
    """One background derivation's share of a :class:`DerivationBudget`."""

    def __init__(self, budget: "DerivationBudget", nbytes: int, input_bytes: int):
        self.budget = budget
        self.nbytes = nbytes
        self.input_bytes = input_bytes
        self._open = True

    def settle(self, entries: Optional[Dict[Any, Any]]) -> None:
        """The derivation finished: learn its derived size (when it produced entries) and free
        its share. Settling twice, or after :meth:`release`, does nothing."""
        self.budget._close(self, None if entries is None else held_bytes(entries))

    def release(self) -> None:
        """Free the share without measuring (cancelled, failed or dropped)."""
        self.budget._close(self, None)


class DerivationBudget:
    """Bytes held for frames derived ahead of the one shown, shared by every playback.

    ``reserve(frame)`` admits a derivation when nothing is in flight, or when the bytes already
    reserved plus this one's estimate (its input arrays plus the largest derived size of the
    last few frames) fit the budget. A refused derivation is simply not started: the renderer
    builds that frame when it is shown, as without prefetch. Derived data are display geometry;
    the budget never changes what is drawn, only how far ahead it is built."""

    def __init__(self, limit_bytes: Optional[int] = None):
        self._limit = limit_bytes
        self._lock = threading.Lock()
        self._open: Dict[int, int] = {}
        self._recent: List[int] = []
        self.in_flight_bytes = 0
        self.peak_bytes = 0  # the largest in-flight total reached
        self.admitted = 0
        self.refused = 0

    @property
    def limit_bytes(self) -> int:
        return derive_budget_bytes_default() if self._limit is None else max(0, int(self._limit))

    def derived_estimate(self) -> int:
        with self._lock:
            return max(self._recent, default=0)

    def estimate(self, frame: ParticleFrame) -> Tuple[int, int]:
        """(reserved bytes, input bytes) a derivation of ``frame`` would take now."""
        inputs = frame_input_bytes(frame)
        return inputs + self.derived_estimate(), inputs

    def reserve(self, frame: ParticleFrame) -> Optional[Reservation]:
        nbytes, inputs = self.estimate(frame)
        limit = self.limit_bytes
        with self._lock:
            if limit and self._open and self.in_flight_bytes + nbytes > limit:
                self.refused += 1
                return None
            reservation = Reservation(self, nbytes, inputs)
            self._open[id(reservation)] = nbytes
            self.in_flight_bytes += nbytes
            self.peak_bytes = max(self.peak_bytes, self.in_flight_bytes)
            self.admitted += 1
            return reservation

    def _close(self, reservation: Reservation, derived_bytes: Optional[int]) -> None:
        with self._lock:
            nbytes = self._open.pop(id(reservation), None)
            if nbytes is None:
                return
            reservation._open = False
            self.in_flight_bytes -= nbytes
            if derived_bytes is not None:
                self._recent = (self._recent + [derived_bytes])[-_RECENT_SIZES:]

    @property
    def in_flight(self) -> int:
        with self._lock:
            return len(self._open)


_BUDGET = DerivationBudget()


def derivation_budget() -> DerivationBudget:
    """The budget every playback's background derivations share (one pool, one memory)."""
    return _BUDGET


def derive_ahead_default() -> int:
    """Frames derived ahead of the one shown: the prefetch setting (by default one more than the
    worker processes, so every process has a frame to work on)."""
    return prefetch_frames_default()


class DeriveAhead:
    """Background derivation of the next frames of an in-memory playback.

    ``schedule(i, step, deriver)`` submits the frames after ``i`` in the scrub direction (before
    it when ``step`` is negative) and cancels queued work outside that window. ``claim(i)`` runs
    right before frame ``i`` is shown: it cancels a derivation that has not started (the
    renderer builds it, as without prefetch), waits for one in flight and merges its entries
    into the frame, and clears what the previously shown frame still holds, so an in-memory
    playback never accumulates geometry the renderer did not take.

    Every submission reserves its share of the deriver's :class:`DerivationBudget`; the window
    stops at the first frame the budget refuses (``budget_stops`` counts those schedules), and
    a later ``schedule`` call takes it up once shown frames have released their shares.
    """

    def __init__(self, frames: Sequence[ParticleFrame], ahead: Optional[int] = None):
        self.frames = frames
        self.ahead = derive_ahead_default() if ahead is None else max(0, int(ahead))
        self._pending: Dict[int, Future] = {}
        self._reserved: Dict[int, Reservation] = {}
        self._lock = threading.Lock()
        self._shown: Optional[int] = None
        self.scheduled = 0  # derivations submitted
        self.budget_stops = 0  # schedules whose window the budget cut short
        self.merged = 0  # frames whose entries were merged before they were shown
        self.waits = 0  # claims that waited for a derivation still running
        self.failures = 0  # derivations that raised (the renderer builds those pieces)

    def schedule(self, i: int, step: int, deriver: Deriver) -> List[int]:
        n = len(self.frames)
        direction = -1 if step < 0 else 1
        window = [j for j in (i + k * direction for k in range(1, self.ahead + 1)) if 0 <= j < n]
        scheduled: List[int] = []
        with self._lock:
            for j in [j for j in self._pending if j not in window]:
                self._pending.pop(j).cancel()  # a running one finishes and is dropped
                self._release(j)
            for j in window:
                if j in self._pending:
                    continue
                frame = self.frames[j]
                reservation = deriver.budget.reserve(frame)
                if reservation is None:  # nearest frames first: the farther ones wait too
                    self.budget_stops += 1
                    break
                future = deriver.submit(frame) or deriver.submit_local(frame)
                self._pending[j] = future
                self._reserved[j] = reservation
                self.scheduled += 1
                scheduled.append(j)
        return scheduled

    def _release(self, j: int, entries: Optional[Dict[Any, Any]] = None) -> None:
        """Free frame ``j``'s budget share, learning its derived size when ``entries`` came back."""
        reservation = self._reserved.pop(j, None)
        if reservation is not None:
            reservation.settle(entries)

    def claim(self, i: int) -> bool:
        """Prepare frame ``i`` to be shown; ``True`` when background entries were merged."""
        with self._lock:
            previous, self._shown = self._shown, i
            future = self._pending.pop(i, None)
            reservation = self._reserved.pop(i, None)
        if previous is not None and previous != i and 0 <= previous < len(self.frames):
            self.frames[previous].derived.clear()
        if future is None or future.cancel():
            if reservation is not None:
                reservation.release()
            return False
        if not future.done():
            self.waits += 1
        try:
            entries = future.result()
        except (CancelledError, Exception):  # noqa: BLE001 - any failure: the renderer builds it
            self.failures += 1
            if reservation is not None:
                reservation.release()
            return False
        merge_derived(self.frames[i], entries)
        if reservation is not None:
            reservation.settle(entries)  # the entries now belong to the frame being shown
        self.merged += 1
        return True

    def cancel(self) -> None:
        """Drop every queued derivation (the playback was replaced or closed)."""
        with self._lock:
            pending, self._pending = list(self._pending.values()), {}
            reserved, self._reserved = list(self._reserved.values()), {}
        for future in pending:
            future.cancel()
        for reservation in reserved:
            reservation.release()

    def wait(self, timeout: Optional[float] = None) -> None:
        """Wait for every scheduled derivation (tests, measurements)."""
        with self._lock:
            futures = list(self._pending.values())
        for future in futures:
            try:
                future.result(timeout=timeout)
            except Exception:  # noqa: BLE001
                pass
