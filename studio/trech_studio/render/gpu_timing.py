"""Measured GPU frame time from timestamp queries; a display measurement, never simulated state.

The renderer's main pass writes a timestamp at its beginning and end on every ``every``-th frame
(when the device has the ``timestamp-query`` feature). The two values are resolved into a small
buffer and read back after submission, so a sampled frame waits for the GPU; sampling one frame in
eight keeps that stall rare. WebGPU timestamps are in nanoseconds. Adapters without the feature
report the reason instead of a number, and scheduling falls back to CPU timing alone.
"""
from __future__ import annotations

from typing import Optional

import numpy as np
import wgpu

FEATURE = "timestamp-query"


def device_features(adapter) -> list[str]:
    """Optional features the renderer asks for on this adapter."""
    try:
        return [FEATURE] if FEATURE in adapter.features else []
    except Exception:  # noqa: BLE001 - feature listing differs across wgpu-py versions
        return []


class GpuFrameTimer:
    """Samples the duration of one render pass every ``every`` frames."""

    def __init__(self, device, every: int = 8) -> None:
        if every < 1:
            raise ValueError("GPU timing interval must be at least one frame")
        self.every = every
        self.samples = 0
        self.last_seconds: Optional[float] = None
        self._frame = 0
        self._armed = False
        self._query_set = None
        self._resolve = None
        try:
            self.supported = FEATURE in device.features
        except Exception:  # noqa: BLE001
            self.supported = False
        self.reason = "" if self.supported else "device has no timestamp-query feature"
        if self.supported:
            try:
                self._query_set = device.create_query_set(type=wgpu.QueryType.timestamp, count=2)
                self._resolve = device.create_buffer(
                    size=16, usage=wgpu.BufferUsage.QUERY_RESOLVE | wgpu.BufferUsage.COPY_SRC)
            except Exception as exc:  # noqa: BLE001 - backend refused the query set
                self.supported = False
                self.reason = f"timestamp query set unavailable: {exc}"

    def pass_timestamp_writes(self) -> Optional[dict]:
        """``timestamp_writes`` for this frame's render pass, or None when this frame is not sampled."""
        self._armed = False
        if not self.supported:
            return None
        self._frame += 1
        if (self._frame - 1) % self.every:
            return None
        self._armed = True
        return {"query_set": self._query_set, "beginning_of_pass_write_index": 0,
                "end_of_pass_write_index": 1}

    def resolve(self, encoder) -> None:
        """After the sampled pass ends: copy the two timestamps into the readable buffer."""
        if self._armed:
            encoder.resolve_query_set(self._query_set, 0, 2, self._resolve, 0)

    def read(self, queue) -> Optional[float]:
        """After submission: the sampled pass's seconds (waits for the GPU), or None."""
        if not self._armed:
            return None
        self._armed = False
        try:
            data = np.frombuffer(bytes(queue.read_buffer(self._resolve)), dtype=np.uint64)
        except Exception as exc:  # noqa: BLE001 - a lost device or a backend without readback
            self.supported = False
            self.reason = f"timestamp readback failed: {exc}"
            return None
        if data.size < 2 or data[1] <= data[0]:
            return None  # a backend may report equal or reset timestamps for an empty pass
        self.last_seconds = float(data[1] - data[0]) * 1e-9
        self.samples += 1
        return self.last_seconds

    def info(self) -> dict:
        return {
            "gpu_timestamps_supported": self.supported,
            "gpu_timestamps_reason": self.reason,
            "gpu_timing_interval_frames": self.every,
            "gpu_timing_samples": self.samples,
            "gpu_pass_seconds_last": self.last_seconds,
        }
