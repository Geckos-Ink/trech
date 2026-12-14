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

``TRECH_STUDIO_DERIVE_PROCESSES`` sets the pool size (``0``: no processes, derive on the
prefetch thread as before). The default is half the CPUs, at least 1 and at most 4. Workers are
started with ``spawn`` and import only this module's NumPy-side dependencies, never wgpu or Qt.
Derived data are display geometry, never physics; a failed or cancelled derivation only means
the renderer builds that piece itself.
"""

from __future__ import annotations

import atexit
import copy
import multiprocessing
import threading
from concurrent.futures import CancelledError, Future, ProcessPoolExecutor
from concurrent.futures.process import BrokenProcessPool
from typing import Any, Dict, List, Optional, Sequence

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

    def __init__(self, settings: DerivationSettings, use_processes: bool = True):
        self.settings = settings
        self.use_processes = use_processes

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
    """

    def __init__(self, frames: Sequence[ParticleFrame], ahead: Optional[int] = None):
        self.frames = frames
        self.ahead = derive_ahead_default() if ahead is None else max(0, int(ahead))
        self._pending: Dict[int, Future] = {}
        self._lock = threading.Lock()
        self._shown: Optional[int] = None
        self.scheduled = 0  # derivations submitted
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
            for j in window:
                if j in self._pending:
                    continue
                frame = self.frames[j]
                future = deriver.submit(frame) or deriver.submit_local(frame)
                self._pending[j] = future
                self.scheduled += 1
                scheduled.append(j)
        return scheduled

    def claim(self, i: int) -> bool:
        """Prepare frame ``i`` to be shown; ``True`` when background entries were merged."""
        with self._lock:
            previous, self._shown = self._shown, i
            future = self._pending.pop(i, None)
        if previous is not None and previous != i and 0 <= previous < len(self.frames):
            self.frames[previous].derived.clear()
        if future is None or future.cancel():
            return False
        if not future.done():
            self.waits += 1
        try:
            entries = future.result()
        except (CancelledError, Exception):  # noqa: BLE001 - any failure: the renderer builds it
            self.failures += 1
            return False
        merge_derived(self.frames[i], entries)
        self.merged += 1
        return True

    def cancel(self) -> None:
        """Drop every queued derivation (the playback was replaced or closed)."""
        with self._lock:
            pending, self._pending = list(self._pending.values()), {}
        for future in pending:
            future.cancel()

    def wait(self, timeout: Optional[float] = None) -> None:
        """Wait for every scheduled derivation (tests, measurements)."""
        with self._lock:
            futures = list(self._pending.values())
        for future in futures:
            try:
                future.result(timeout=timeout)
            except Exception:  # noqa: BLE001
                pass
