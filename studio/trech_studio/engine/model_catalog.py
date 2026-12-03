"""Find and read model files for the model browser (file IO only; parsing is ``model_catalog``).

Scans the repository's model folders, the ``trech-ml`` store and any folder the user added for
``generic_surrogate_v1/v2/v3`` JSON files, evolved TorchScript twins (``*.arch.json`` beside a
``.pt``), TorchScript modules described only by their ``.pt.io.json`` sidecar, and the
``ridge_optics_n_v1`` / ``logistic_stratifier_v1`` loader formats, bare TorchScript ``.pt`` modules
with neither (listed as positional-only), and reads ``trech_arch_outcome_v1`` records so each generated model shows what the
engine decided about it. Each file is hashed (SHA-256) so a loaded run's recorded model snapshot
can be matched by bytes, not by name. Nothing is executed or loaded as a model.
"""
from __future__ import annotations

from dataclasses import dataclass, field
import hashlib
import json
import os
import zipfile
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Sequence

from ..model_catalog import (ModelEntry, describe_model, is_model_payload, outcome_decisions, search_report_path,
                             search_summary)

REPOSITORY_ROOTS = ("data", "examples", "projects", "ml")
GENERATED_ROOT = "build/arch"
SKIP_DIRS = {".git", "node_modules", "__pycache__", ".venv", "venv", "thirds"}
MAX_BYTES = 32 * 1024 * 1024
MAX_FILES = 20000
MARKERS = (b"generic_surrogate_v", b"trech_evolved_arch_v1", b"trech_arch_outcome_v1",
           b"trech_torchscript_io_v1", b"ridge_optics_n_v1", b"logistic_stratifier_v1")


@dataclass
class CatalogScan:
    entries: List[ModelEntry] = field(default_factory=list)
    roots: List[Path] = field(default_factory=list)
    skipped: List[str] = field(default_factory=list)   # "path: reason"
    outcomes: int = 0
    truncated: bool = False


def default_roots(repo_root: Path, store: Optional[Path]) -> List[Path]:
    roots = [Path(repo_root) / name for name in REPOSITORY_ROOTS]
    if store is not None:
        roots.append(Path(store))
    roots.append(Path(repo_root) / GENERATED_ROOT)
    return roots


def _sha256(path: Path) -> Optional[str]:
    digest = hashlib.sha256()
    try:
        with open(path, "rb") as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b""):
                digest.update(chunk)
    except OSError:
        return None
    return digest.hexdigest()


def _within(path: Path, root: Optional[Path]) -> bool:
    if root is None:
        return False
    try:
        path.resolve().relative_to(root.resolve())
        return True
    except (ValueError, OSError):
        return False


def _origin(path: Path, repo_root: Path, store: Optional[Path], generated: bool) -> str:
    if generated:
        return "generated"
    if _within(path, store):
        return "store"
    if any(_within(path, Path(repo_root) / name) for name in REPOSITORY_ROOTS):
        return "repository"
    return "folder"


def _walk(root: Path) -> Iterable[Path]:
    for directory, subdirs, files in os.walk(root):
        subdirs[:] = sorted(d for d in subdirs if d not in SKIP_DIRS and not d.startswith("."))
        for name in sorted(files):
            if name.endswith((".json", ".pt")):
                yield Path(directory) / name


POSITIONAL_NOTE = ("No .pt.io.json sidecar or .arch.json twin: the engine runs this module "
                   "positional-only (inputs and outputs by position), so named ctx.predict calls, "
                   "cascades and operators cannot use it. Write a trech_torchscript_io_v1 sidecar "
                   "with its model_sha256 and feature names to name its IO.")


def _is_torchscript(path: Path) -> bool:
    """True for a TorchScript archive: a zip holding compiled ``code/``. A ``torch.save``
    checkpoint (weights only) is a zip without it and is not a loadable module. The archive's
    member list is read; nothing in it is unpickled or executed."""
    try:
        with zipfile.ZipFile(path) as archive:
            return any("/code/" in name for name in archive.namelist())
    except (OSError, zipfile.BadZipFile):
        return False


def _bare_module(path: Path) -> bool:
    """A ``.pt`` that neither an evolved twin nor an IO sidecar describes."""
    stem = path.name[: -len(".pt")]
    return not (path.with_name(stem + ".arch.json").exists() or
                path.with_name(path.name + ".io.json").exists())


def scan_models(repo_root: Path, store: Optional[Path] = None,
                extra_roots: Sequence[Path] = ()) -> CatalogScan:
    repo_root = Path(repo_root)
    scan = CatalogScan()
    seen: set = set()
    roots = default_roots(repo_root, store) + [Path(p) for p in extra_roots]
    candidates: List[Path] = []
    for root in roots:
        if not root.is_dir() or root.resolve() in seen:
            continue
        seen.add(root.resolve())
        scan.roots.append(root)
        for path in _walk(root):
            candidates.append(path)
            if len(candidates) >= MAX_FILES:
                scan.truncated = True
                break
        if scan.truncated:
            break

    payloads: Dict[Path, dict] = {}
    bare: List[Path] = []
    decisions: Dict[str, list] = {}
    visited: set = set()
    for path in candidates:
        key = path.resolve()
        if key in visited:
            continue
        visited.add(key)
        if path.suffix == ".pt":
            if _bare_module(path) and _is_torchscript(path):
                bare.append(path)
            continue
        if path.name.endswith((".manifest.json", ".search.json", ".worker_request.json",
                               ".worker_result.json")):
            continue
        if path.name.endswith(".pt.io.json") and \
                path.with_name(path.name[: -len(".pt.io.json")] + ".arch.json").exists():
            continue  # the evolved twin already describes this module
        try:
            size = path.stat().st_size
            if size > MAX_BYTES:
                scan.skipped.append(f"{path}: larger than {MAX_BYTES // (1024 * 1024)} MiB")
                continue
            raw = path.read_bytes()
            # Writers may sort keys, so the schema can sit anywhere: search the bytes before
            # paying for a JSON parse.
            if not any(marker in raw for marker in MARKERS):
                continue
            data = json.loads(raw.decode("utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
            scan.skipped.append(f"{path}: {error}")
            continue
        if isinstance(data, dict) and data.get("schema") == "trech_arch_outcome_v1":
            scan.outcomes += 1
            search, note = None, ""
            report_path = search_report_path(data, path)
            if report_path is not None:
                try:
                    search = search_summary(json.loads(report_path.read_text(encoding="utf-8")), data)
                    if search is None:
                        note = f"search report has no candidate history: {report_path}"
                except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
                    note = f"search report not readable: {report_path} ({error})"
            for model, decision in outcome_decisions(data, path).items():
                decision.search, decision.search_note = search, note
                decisions.setdefault(str(Path(model).resolve()), []).append(decision)
            continue
        if is_model_payload(data):
            payloads[path] = data

    for path, data in payloads.items():
        model_path = path
        missing_module = ""
        if data.get("schema") == "trech_evolved_arch_v1" and path.name.endswith(".arch.json"):
            pt = path.with_name(path.name[: -len(".arch.json")] + ".pt")
            if pt.exists():
                model_path = pt
        elif data.get("schema") == "trech_torchscript_io_v1" and path.name.endswith(".pt.io.json"):
            pt = path.with_name(path.name[: -len(".io.json")])
            if pt.exists():
                model_path = pt
            else:
                missing_module = f"the sidecar's module {pt.name} is not in this folder"
        resolved = str(model_path.resolve())
        trained = data.get("trained_from") if isinstance(data.get("trained_from"), dict) else {}
        generated = resolved in decisions or trained.get("generator") in ("evolvo_gfsl_nn", "classic_native")
        entry = describe_model(data, path, _origin(path, repo_root, store, generated))
        entry.path = model_path
        if model_path != path:
            entry.descriptor = path
        entry.decisions = decisions.get(resolved, [])
        entry.sha256 = _sha256(model_path)
        if missing_module:
            entry.error = missing_module
        elif data.get("schema") == "trech_torchscript_io_v1" and \
                data.get("model_sha256") not in (None, entry.sha256):
            # GenericSurrogate refuses such a pair: the sidecar describes other module bytes.
            entry.error = "the sidecar's model_sha256 does not match this module; the engine refuses to load it"
        try:
            entry.size_bytes = model_path.stat().st_size
        except OSError:
            entry.size_bytes = None
        scan.entries.append(entry)
    for path in bare:
        resolved = str(path.resolve())
        entry = ModelEntry(path=path, name=path.name,
                           origin=_origin(path, repo_root, store, resolved in decisions),
                           format="torchscript", schema="TorchScript module, positional IO",
                           names_from="positional", note=POSITIONAL_NOTE)
        entry.decisions = decisions.get(resolved, [])
        entry.sha256 = _sha256(path)
        try:
            entry.size_bytes = path.stat().st_size
        except OSError:
            entry.size_bytes = None
        scan.entries.append(entry)
    scan.entries.sort(key=lambda e: str(e.path))
    return scan
