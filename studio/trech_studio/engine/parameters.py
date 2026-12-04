"""Typed JavaScript scenario parameters exposed by ``trech inspect``.

Scenario evaluation remains owned by the engine: Studio never regex-parses JavaScript. The
inspect command runs the same QuickJS loader as a real run and returns the TRECH_VALUE metadata
plus the resolved config, without initializing Geant4.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import subprocess
from typing import Any, Callable, Dict, Iterable, List, Optional

from .locator import EngineLocation


@dataclass(frozen=True)
class ScenarioParameter:
    id: str
    type: str
    label: str
    default: Any
    value: Any
    description: str = ""
    group: str = "Scenario"
    unit: str = ""
    minimum: Optional[float] = None
    maximum: Optional[float] = None
    step: Optional[float] = None
    choices: tuple[Any, ...] = ()

    @classmethod
    def from_dict(cls, raw: Dict[str, Any]) -> "ScenarioParameter":
        return cls(
            id=str(raw["id"]),
            type=str(raw["type"]),
            label=str(raw.get("label", raw["id"])),
            default=raw.get("default"),
            value=raw.get("value", raw.get("default")),
            description=str(raw.get("description", "")),
            group=str(raw.get("group", "Scenario")),
            unit=str(raw.get("unit", "")),
            minimum=float(raw["min"]) if "min" in raw else None,
            maximum=float(raw["max"]) if "max" in raw else None,
            step=float(raw["step"]) if "step" in raw else None,
            choices=tuple(raw.get("choices", ())),
        )


@dataclass(frozen=True)
class ScenarioInspection:
    config: Dict[str, Any]
    parameters: tuple[ScenarioParameter, ...]
    sources: tuple[Path, ...] = ()
    studio: Dict[str, Any] = field(default_factory=dict)
    # ``authoring.validation``: the bundle's TRECH_VALIDATIONS declarations, as the
    # engine's loader returned them (graded by the validation suite's evaluator).
    validation: Dict[str, Any] = field(default_factory=dict)
    # ``config_unknown_keys``: config keys the engine's parser never reads (a
    # misspelling such as ``beam.positionMm``); empty when the engine found none.
    unknown_keys: tuple[str, ...] = ()
    # ``config_error``: the engine's located parse error when the composed config
    # would be refused by ``trech run`` (``run must be an object (got number)``);
    # empty when it parses.
    config_error: str = ""


def inspection_from_json(text: str) -> ScenarioInspection:
    raw = json.loads(text)
    if not isinstance(raw, dict) or not isinstance(raw.get("config"), dict):
        raise ValueError("engine inspection did not contain a config object")
    params = raw.get("parameters", [])
    if not isinstance(params, list):
        raise ValueError("engine inspection parameters must be an array")
    authoring = raw.get("authoring", {})
    if not isinstance(authoring, dict):
        raise ValueError("engine authoring metadata must be an object")
    sources = authoring.get("sources", [])
    if not isinstance(sources, list) or not all(isinstance(p, str) for p in sources):
        raise ValueError("engine authoring sources must be path strings")
    studio = authoring.get("studio", {})
    if not isinstance(studio, dict) or (studio and studio.get("schema") != "trech_studio_v1"):
        raise ValueError("TRECH_STUDIO must declare schema trech_studio_v1")
    for key in ("title", "description"):
        if key in studio and not isinstance(studio[key], str):
            raise ValueError(f"TRECH_STUDIO {key} must be text")
    processes = studio.get("processes", [])
    if (not isinstance(processes, list) or len(processes) > 64 or
            any(not isinstance(p, dict) or not all(isinstance(p.get(k, ""), str)
                for k in ("id", "label", "kind", "description")) for p in processes)):
        raise ValueError("TRECH_STUDIO processes must be at most 64 text descriptors")
    panels = studio.get("panels", {})
    if not isinstance(panels, dict) or any(not isinstance(v, bool) for v in panels.values()):
        raise ValueError("TRECH_STUDIO panels must map dock identifiers to booleans")
    validation = authoring.get("validation", {})
    if not isinstance(validation, dict):
        raise ValueError("engine authoring validation must be an object")
    unknown_keys = raw.get("config_unknown_keys", [])
    if not isinstance(unknown_keys, list) or not all(isinstance(k, str) for k in unknown_keys):
        raise ValueError("engine config_unknown_keys must be an array of key paths")
    config_error = raw.get("config_error", "")
    if not isinstance(config_error, str):
        raise ValueError("engine config_error must be text")
    return ScenarioInspection(
        config=raw["config"],
        parameters=tuple(ScenarioParameter.from_dict(item) for item in params),
        sources=tuple(Path(p) for p in sources), studio=studio, validation=validation,
        unknown_keys=tuple(unknown_keys), config_error=config_error,
    )


def inspect_scenario(
    engine: EngineLocation,
    experiment: Path,
    parameter_args: Optional[List[str]] = None,
) -> ScenarioInspection:
    if not engine.available or engine.path is None:
        raise RuntimeError(engine.describe())
    experiment = Path(experiment).resolve()
    args = [str(engine.path), "inspect", str(experiment)]
    if parameter_args:
        args.extend(parameter_args)
    completed = subprocess.run(
        args,
        cwd=str(experiment.parent),
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    if completed.returncode != 0:
        detail = (
            completed.stderr.strip()
            or completed.stdout.strip()
            or "scenario inspection failed"
        )
        raise RuntimeError(detail)
    return inspection_from_json(completed.stdout)


_REJECTED_OVERRIDE = re.compile(r"TRECH_VALUE '([^']+)' override ([^\n]+)")


@dataclass(frozen=True)
class DroppedOverride:
    """A carried-over option value the scenario's new declarations no longer accept."""

    id: str
    value: str  # the command-line JSON text that was rejected
    reason: str  # the engine's words, e.g. "must be one of the declared choices"


def rejected_override(message: str) -> Optional[tuple[str, str]]:
    """The ``(id, reason)`` of the override an inspection error rejects, or None."""
    match = _REJECTED_OVERRIDE.search(message)
    return (match.group(1), match.group(2).strip()) if match else None


def inspect_keeping_valid_overrides(
    engine: EngineLocation,
    experiment: Path,
    parameter_args: List[str],
    pinned: Iterable[str] = (),
    inspect: Callable[..., ScenarioInspection] = None,
) -> tuple[ScenarioInspection, List[DroppedOverride]]:
    """Inspect with carried-over ``--param id=json`` overrides, dropping each one the engine rejects.

    Choices and ranges may depend on other options: a scenario that lists its molecules from a
    ``data_dir`` offers different choices once that directory changes, so a value chosen before
    can become invalid. The engine names the rejected option; it is dropped (back to its
    declared default) and inspection is retried. An option in ``pinned`` (the one the user just
    changed) is never dropped: its rejection is raised as the error.
    """
    inspect = inspect or inspect_scenario
    pinned = set(pinned)
    args = list(parameter_args)
    dropped: List[DroppedOverride] = []
    while True:
        try:
            return inspect(engine, experiment, args), dropped
        except RuntimeError as error:
            rejected = rejected_override(str(error))
            if rejected is None or rejected[0] in pinned:
                raise
            name, reason = rejected
            position = next((i for i in range(0, len(args) - 1, 2)
                             if args[i + 1].split("=", 1)[0] == name), None)
            if position is None:
                raise
            dropped.append(DroppedOverride(name, args[position + 1].split("=", 1)[1], reason))
            del args[position:position + 2]
