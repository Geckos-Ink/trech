"""Out-of-core hook emits: EmitStore matches the in-memory loader record for record."""

import json
import threading

from trech_studio.engine.outputs import (EMITS_FILE, EmitStore, HookEmit, load_run_result,
                                         stream_emits_threshold)


def _engine_line(event_id, hook, payload, step_index, tag):
    # The engine's layout: one object per line, keys sorted (nlohmann::json).
    return json.dumps({"event_id": event_id, "hook": hook, "payload": payload,
                       "step_index": step_index, "tag": tag}, separators=(",", ":"), sort_keys=True)


def _write(tmp_path):
    lines = [
        _engine_line(0, "onEventEnd", {"a": 1, "nested": {"tag": "decoy", "step_index": 9}}, -1, "frame"),
        "",
        "# a comment line",
        "{not json",
        _engine_line(1, "onStep", [1, 2, 3], 4, 'quoted "tag" \\ here'),
        json.dumps({"tag": "unsorted", "payload": {"x": 2}, "hook": "onRunEnd", "event_id": 2}),  # fallback
        "[1, 2]",  # not an object: skipped by both loaders
        _engine_line(3, "onEventEnd", None, -1, "frame"),
        _engine_line(4, "onEventEnd", "text,\"step_index\":7,\"tag\":\"x\"}", -1, "frame"),
    ]
    (tmp_path / EMITS_FILE).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return tmp_path


def _tuples(emits):
    return [(e.hook, e.tag, e.event_id, e.step_index, e.payload) for e in emits]


def test_streamed_matches_eager(tmp_path):
    out = _write(tmp_path)
    eager = load_run_result(out, stream_emits=False)
    streamed = load_run_result(out, stream_emits=True)
    assert not eager.emits_streamed and streamed.emits_streamed
    assert isinstance(streamed.emits, EmitStore)
    assert _tuples(streamed.emits) == _tuples(eager.emits)
    assert len(streamed.emits) == 5
    assert streamed.emit_tags() == eager.emit_tags()
    assert _tuples(streamed.emits_by_tag("frame")) == _tuples(eager.emits_by_tag("frame"))
    assert streamed.summary()["emits_streamed"] is True


def test_payloads_load_on_demand_and_are_cached(tmp_path):
    store = EmitStore(_write(tmp_path) / EMITS_FILE, cache_size=2)
    assert store.payload_reads == 0  # indexing reads no payload
    assert [e.tag for e in store if e.tag == "frame"] == ["frame"] * 3
    assert store.payload_reads == 0  # filtering by tag reads none either
    first = store[0].payload
    assert first == {"a": 1, "nested": {"tag": "decoy", "step_index": 9}}
    assert store[0].payload == first and store.payload_reads == 1
    store[1].payload, store[2].payload, store[0].payload  # 0 was evicted (cache of 2)
    assert store.payload_reads == 4
    assert store[-1].tag == "frame" and store[-1].payload.startswith("text,")
    assert [e.event_id for e in store[1:3]] == [1, 2]
    store.close()


def test_threaded_reads(tmp_path):
    store = EmitStore(_write(tmp_path) / EMITS_FILE, cache_size=1)
    expected = [e.payload for e in store]
    seen, errors = [], []

    def read():
        try:
            for _ in range(50):
                seen.append([e.payload for e in store])
        except Exception as exc:  # pragma: no cover - reported below
            errors.append(exc)

    threads = [threading.Thread(target=read) for _ in range(4)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert not errors and all(s == expected for s in seen)


def test_threshold(tmp_path, monkeypatch):
    out = _write(tmp_path)
    monkeypatch.setenv("TRECH_STUDIO_STREAM_EMITS_BYTES", "0")
    assert stream_emits_threshold() == 0 and load_run_result(out).emits_streamed
    monkeypatch.setenv("TRECH_STUDIO_STREAM_EMITS_BYTES", str(10 ** 9))
    result = load_run_result(out)
    assert not result.emits_streamed and all(isinstance(e, HookEmit) for e in result.emits)
    monkeypatch.setenv("TRECH_STUDIO_STREAM_EMITS_BYTES", "junk")
    assert stream_emits_threshold() == 64 * 1024 * 1024


def test_missing_file_is_empty(tmp_path):
    assert len(load_run_result(tmp_path, stream_emits=True).emits) == 0
