"""The wgpu real-time viewport (pure rendering).

Receives a ``SceneModel`` (+ trajectories, planned) and draws it with WebGPU/WGSL — Vulkan on
Linux/Windows, Metal on macOS, chosen by wgpu-native automatically. This layer never reads
engine files and never computes physics: it only turns a scene into pixels. Anything it draws
that the engine did not emit (the ground grid, placeholder meshes) is a labelled rendering
choice, per the Studio contracts in root AGENTS.md.

``WGPU_AVAILABLE`` reflects whether the wgpu import succeeded so the UI can fall back to a
message widget instead of failing to launch on a machine without a working GPU stack.
The exports load lazily, so a module that needs no GPU (``frame_derivation`` in a derivation
worker process) imports neither wgpu nor Qt.
"""

import importlib

__all__ = ["Camera", "WGPU_AVAILABLE", "create_viewport"]
_EXPORTS = {"Camera": ".camera", "WGPU_AVAILABLE": ".viewport", "create_viewport": ".viewport"}


def __getattr__(name):
    if name in _EXPORTS:
        return getattr(importlib.import_module(_EXPORTS[name], __name__), name)
    raise AttributeError(f"module {__name__!r} has no attribute {name!r}")
