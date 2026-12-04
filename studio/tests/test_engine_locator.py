"""Engine discovery checks the inspection bridge and preserves explicit choices."""
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from trech_studio.engine.locator import EngineLocation, locate_engine
from trech_studio.engine.parameters import inspect_scenario


def _engine(path, *, compatible=True, modified=1):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f"#!{sys.executable}\n" + '''
import json, pathlib, sys
assert sys.argv[1] == 'inspect'
experiment = pathlib.Path(sys.argv[2])
assert experiment.is_absolute()
assert pathlib.Path.cwd() == experiment.parent
raw = {'config': {'detector': {'worldSizeMm': 124}},
       'parameters': [{'id': 'studio_probe', 'type': 'integer', 'value': 124}],
       'authoring': {'sources': [str(experiment), str(experiment.with_suffix('.ui.js'))],
                     'studio': {'schema': 'trech_studio_v1', 'title': 'Studio engine probe'}}}
''' + ("del raw['authoring']\n" if not compatible else "") +
        "print(json.dumps(raw))\n", encoding="utf-8")
    path.chmod(0o755)
    os.utime(path, (modified, modified))
    return path


def _isolate(monkeypatch):
    monkeypatch.delenv("TRECH_BIN", raising=False)
    monkeypatch.setenv("PATH", "")


def test_newest_compatible_build_wins_over_dev_prefix(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    _engine(tmp_path / "build/dev/trech", modified=10)
    release = _engine(tmp_path / "build/rel/trech", modified=20)
    location = locate_engine(tmp_path)
    assert location.path == release
    assert location.source == "build" and location.available


def test_newer_incompatible_build_falls_back_to_working_bridge(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    _engine(tmp_path / "build/dev/trech", compatible=False, modified=20)
    release = _engine(tmp_path / "build/rel/trech", modified=10)
    assert locate_engine(tmp_path).path == release


def test_all_failed_probes_report_paths_and_rebuild_advice(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    dev = _engine(tmp_path / "build/dev/trech", compatible=False)
    location = locate_engine(tmp_path)
    assert not location.available
    assert str(dev) in location.describe()
    assert "inspection protocol" in location.describe()
    assert "Rebuild" in location.describe()


def test_probe_timeout_is_bounded_and_reported(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    _engine(tmp_path / "build/dev/trech")

    def timeout(args, **kwargs):
        assert kwargs["timeout"] == 3
        raise subprocess.TimeoutExpired(args, 3)

    monkeypatch.setattr("trech_studio.engine.locator.subprocess.run", timeout)
    location = locate_engine(tmp_path)
    assert not location.available
    assert "timed out after 3 seconds" in location.describe()


def test_explicit_and_environment_choices_are_not_replaced(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    dev = _engine(tmp_path / "build/dev/trech")
    explicit = _engine(tmp_path / "explicit", compatible=False)
    assert locate_engine(tmp_path, explicit).path == explicit
    monkeypatch.setenv("TRECH_BIN", str(explicit))
    assert locate_engine(tmp_path).path == explicit
    missing = tmp_path / "missing"
    monkeypatch.setenv("TRECH_BIN", str(missing))
    location = locate_engine(tmp_path)
    assert not location.available and location.path == missing
    assert str(missing) in location.describe()
    assert dev.is_file()


def test_nonexecutable_override_is_unavailable_without_fallback(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    _engine(tmp_path / "build/dev/trech")
    invalid = tmp_path / "not-executable"
    invalid.write_text("not a binary", encoding="utf-8")
    location = locate_engine(tmp_path, invalid)
    assert not location.available
    assert "not an executable file" in location.describe()


def test_direct_relative_location_survives_inspection_cwd(tmp_path, monkeypatch):
    monkeypatch.chdir(tmp_path)
    binary = _engine(tmp_path / "bin/trech")
    experiment = tmp_path / "scenario/probe.js"
    experiment.parent.mkdir()
    experiment.write_text("", encoding="utf-8")
    location = EngineLocation(Path("bin/trech"), "test")
    assert location.path == binary
    inspection = inspect_scenario(location, experiment)
    assert inspection.config["detector"]["worldSizeMm"] == 124


def test_path_fallback_is_probed(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    binary = _engine(tmp_path / "bin/trech")
    monkeypatch.setenv("PATH", str(binary.parent))
    location = locate_engine(tmp_path)
    assert location.path == binary and location.source == "path"


def test_equal_timestamps_keep_conventional_dev_preference(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    dev = _engine(tmp_path / "build/dev/trech")
    _engine(tmp_path / "build/rel/trech")
    assert locate_engine(tmp_path).path == dev


def test_missing_engine_remains_optional(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    location = locate_engine(tmp_path)
    assert not location.available and location.path is None
    assert "not found" in location.describe()


def test_disappearing_build_metadata_does_not_block_other_candidates(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    vanished = _engine(tmp_path / "build/dev/trech", modified=20)
    release = _engine(tmp_path / "build/rel/trech", modified=10)
    original_stat = Path.stat

    def stat_during_rebuild(path, *args, **kwargs):
        if path == vanished:
            raise FileNotFoundError("candidate replaced by concurrent rebuild")
        return original_stat(path, *args, **kwargs)

    monkeypatch.setattr(Path, "stat", stat_during_rebuild)
    location = locate_engine(tmp_path)
    assert location.available and location.path == release


def test_unwritable_probe_directory_keeps_viewer_usable(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    _engine(tmp_path / "build/dev/trech")

    def unavailable_temporary_directory(*args, **kwargs):
        raise PermissionError("temporary directory is read-only")

    monkeypatch.setattr("trech_studio.engine.locator.tempfile.TemporaryDirectory",
                        unavailable_temporary_directory)
    location = locate_engine(tmp_path)
    assert not location.available
    assert "temporary directory is read-only" in location.describe()


def test_symlink_loop_override_reports_error_without_fallback(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    _engine(tmp_path / "build/dev/trech")
    loop = tmp_path / "loop"
    loop.symlink_to("loop")
    location = locate_engine(tmp_path, loop)
    assert not location.available and location.source == "override"
    assert "could not resolve engine binary" in location.describe()


def test_build_directory_read_error_still_allows_path_engine(tmp_path, monkeypatch):
    _isolate(monkeypatch)
    build = tmp_path / "build"
    build.mkdir()
    binary = _engine(tmp_path / "bin/trech")
    monkeypatch.setenv("PATH", str(binary.parent))
    original_iterdir = Path.iterdir

    def unreadable_build(path):
        if path == build:
            raise PermissionError("build directory is unreadable")
        return original_iterdir(path)

    monkeypatch.setattr(Path, "iterdir", unreadable_build)
    location = locate_engine(tmp_path)
    assert location.available and location.path == binary and location.source == "path"


def _engines_binary(path, body):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f"#!{sys.executable}\nimport json, sys\nassert sys.argv[1:] == ['engines']\n" + body,
                    encoding="utf-8")
    path.chmod(0o755)
    return EngineLocation(path, "override")


def test_js_engine_probe_reads_the_engines_report(tmp_path):
    from trech_studio.engine.locator import probe_js_engines
    report = {"schema": "trech_js_engines_v1", "available": ["quickjs", "v8"], "default": "quickjs",
              "identity": {"quickjs": "quickjs 2026-06-04", "v8": "v8 15.9.128.11"}}
    engines = probe_js_engines(_engines_binary(tmp_path / "v8" / "trech", f"print(json.dumps({report!r}))\n"))
    assert engines.available == ["quickjs", "v8"] and engines.default == "quickjs" and not engines.error
    assert engines.describe("v8") == "v8 15.9.128.11"
    # A default the binary cannot honour ($TRECH_JS_ENGINE=v8 on a QuickJS build) is reported.
    bad = {"schema": "trech_js_engines_v1", "available": ["quickjs"], "default": None,
           "default_error": "JavaScript engine 'v8' is not built into this binary"}
    engines = probe_js_engines(_engines_binary(tmp_path / "q" / "trech", f"print(json.dumps({bad!r}))\n"))
    assert engines.available == ["quickjs"] and engines.default is None and "not built" in engines.error


def test_js_engine_probe_tolerates_an_engine_without_the_command(tmp_path):
    from trech_studio.engine.locator import probe_js_engines
    old = _engines_binary(tmp_path / "old" / "trech", "print('Error: Unknown command: engines', file=sys.stderr)\nsys.exit(2)\n")
    engines = probe_js_engines(old)
    assert engines.available == [] and "Unknown command" in engines.error
    assert probe_js_engines(EngineLocation(None, "missing")).available == []


def test_js_engine_probe_against_built_engines():
    import pytest
    from trech_studio.engine.locator import probe_js_engines
    root = Path(__file__).resolve().parents[2] / "build"
    built = [p for p in (root / "rel" / "trech", root / "v8" / "trech") if p.is_file()]
    if not built:
        pytest.skip("no built engine")
    for path in built:
        engines = probe_js_engines(EngineLocation(path, "override"), timeout=30)
        assert "quickjs" in engines.available and engines.default in engines.available, engines
        assert engines.describe("quickjs").startswith("quickjs ")


def _wait_for(probe, seen, seconds=10.0):
    import time
    from PySide6.QtCore import QCoreApplication
    deadline = time.monotonic() + seconds
    while not seen and time.monotonic() < deadline:
        QCoreApplication.processEvents()
        time.sleep(0.01)
    return seen


def test_async_js_engine_probe_reports_without_blocking(tmp_path):
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
    from PySide6.QtWidgets import QApplication
    from trech_studio.ui.js_engines import JsEngineProbe
    QApplication.instance() or QApplication([])
    report = {"schema": "trech_js_engines_v1", "available": ["quickjs", "v8"], "default": "v8",
              "identity": {"v8": "v8 15.9.128.11"}}
    good = _engines_binary(tmp_path / "good" / "trech", f"print(json.dumps({report!r}))\n")
    probe = JsEngineProbe(timeout_ms=10000)
    seen = []
    probe.finished.connect(seen.append)
    probe.start(good)
    assert probe.is_running()  # start returns at once; the report arrives through the signal
    engines = _wait_for(probe, seen)[0]
    assert engines.available == ["quickjs", "v8"] and engines.default == "v8" and not probe.is_running()
    # The last request wins: a probe replaced before it answers never reports.
    slow = _engines_binary(tmp_path / "slow" / "trech", "import time; time.sleep(5)\n")
    seen.clear()
    probe.start(slow)
    probe.start(good)
    assert len(_wait_for(probe, seen)) == 1 and seen[0].available == ["quickjs", "v8"]
    # A probe that outlives its timeout is killed and reported as timed out.
    quick = JsEngineProbe(timeout_ms=200)
    seen.clear()
    quick.finished.connect(seen.append)
    quick.start(slow)
    assert "timed out" in _wait_for(quick, seen)[0].error
    # A missing engine or a failing binary is an error report, never an exception.
    seen.clear()
    quick.start(EngineLocation(None, "missing"))
    assert seen and seen[0].available == []
    failing = _engines_binary(tmp_path / "old" / "trech", "sys.exit('unknown command engines')\n")
    seen.clear()
    probe.start(failing)
    assert "no JavaScript engine report" in _wait_for(probe, seen)[0].error


def test_reinspection_drops_only_the_overrides_the_new_declarations_reject():
    from trech_studio.engine.parameters import inspect_keeping_valid_overrides, rejected_override

    message = "TRECH error: RangeError: TRECH_VALUE 'molecule' override must be one of the declared choices\n    at x"
    assert rejected_override(message) == ("molecule", "must be one of the declared choices")
    assert rejected_override("TRECH error: data_dir does not hold a dataset") is None
    calls = []

    def fake_inspect(engine, experiment, args):
        calls.append(list(args))
        for name, reason in (("molecule", "must be one of the declared choices"), ("count", "is below min")):
            if any(a.startswith(name + "=") for a in args):
                raise RuntimeError(f"TRECH error: RangeError: TRECH_VALUE '{name}' override {reason}")
        return "inspection"

    args = ["--param", 'data_dir="/new"', "--param", 'molecule="benzene"', "--param", "count=-1",
            "--param", 'element="He"']
    result, dropped = inspect_keeping_valid_overrides(None, Path("s.js"), args, pinned=("data_dir",), inspect=fake_inspect)
    assert result == "inspection"
    assert [(d.id, d.value, d.reason) for d in dropped] == [
        ("molecule", '"benzene"', "must be one of the declared choices"), ("count", "-1", "is below min")]
    assert calls[-1] == ["--param", 'data_dir="/new"', "--param", 'element="He"'], "valid overrides are kept"
    assert args[3] == 'molecule="benzene"', "the caller's list is not modified"

    def rejects_pinned(engine, experiment, args):
        raise RuntimeError("TRECH_VALUE 'data_dir' override must be a string")

    try:
        inspect_keeping_valid_overrides(None, Path("s.js"), ['--param', 'data_dir=1'], pinned=("data_dir",), inspect=rejects_pinned)
    except RuntimeError as error:
        assert "data_dir" in str(error)
    else:
        raise AssertionError("a rejected pinned option must raise")
