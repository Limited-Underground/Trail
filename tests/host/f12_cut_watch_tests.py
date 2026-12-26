"""F12 B12: the power-cut log check (tools/f12_cut_watch.py check). No serial port needed."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import f12_cut_watch as w  # noqa: E402


def hold(n, value, step="committed", path="group_qr_pair", kind="send_counter", lane=0, owner=0):
    return (f"W (123) f12cut: F12CUT HOLD n={n} path={path} owner={owner} lane={lane} slot=0 kind={kind} "
            f"step={step} value={value} hold_ms=8000")


def run(lines):
    return w.check(lines)


def cut(*before_and_after, reason=1):
    before, after = before_and_after
    return [*before, f"10:00:00 {w.TARGET} n=9", f"10:00:05 {w.LOST}",
            f"I (300) ot_bench: boot reset_reason={reason}", *after]


def test_pass_counter_committed_cut():
    lines = cut([hold(1, 16, "body"), hold(2, 16), hold(3, 32, "body"), hold(4, 32)],
                [hold(1, 48, "body"), hold(2, 48)])
    failures, _ = run(lines)
    assert failures == [], failures


def test_pass_counter_body_cut_rewrites_same_range():
    # Cut after the body of 48: the lease 33..48 never came into force, so the
    # next boot reserves 33..48 again and commits 48. Nothing was issued twice.
    lines = cut([hold(1, 32), hold(2, 48, "body")], [hold(1, 48, "body"), hold(2, 48)])
    failures, _ = run(lines)
    assert failures == [], failures


def test_fail_counter_reserved_again():
    lines = cut([hold(1, 32), hold(2, 48)], [hold(1, 48), hold(2, 64)])
    failures, _ = run(lines)
    assert any("send counter reserved again" in f for f in failures), failures


def test_floor_rules():
    ok = cut([hold(1, 5, kind="receive_floor", lane=2)], [hold(1, 5, kind="receive_floor", lane=2),
                                                         hold(2, 9, kind="receive_floor", lane=2)])
    assert run(ok)[0] == [], run(ok)
    bad = cut([hold(1, 9, kind="receive_floor", lane=2)], [hold(1, 5, kind="receive_floor", lane=2)])
    assert any("receive floor lowered" in f for f in run(bad)[0])


def test_packet_lane_new_series_needs_a_rekey():
    rekey = "I (900) f5: fresh session committed epoch=7 allocation=2"
    lines = cut([hold(1, 32, path="packet_lane", owner=3)], [rekey, hold(1, 16, path="packet_lane", owner=3)])
    failures, notes = run(lines)
    assert failures == [] and any("new series" in n for n in notes), (failures, notes)
    no_rekey = cut([hold(1, 32, path="packet_lane", owner=3)], [hold(1, 16, path="packet_lane", owner=3)])
    assert any("reserved again" in f for f in run(no_rekey)[0])
    same_boot = [hold(1, 32, path="packet_lane"), hold(2, 16, path="packet_lane")]
    assert any("reserved again" in f for f in run(cut(same_boot, [hold(3, 48, path="packet_lane")]))[0])


def test_other_lane_sets_are_separate():
    # A second group pair (other owner) starts its own counters: no false failure.
    lines = cut([hold(1, 48, owner=17), hold(2, 16, owner=18)], [hold(1, 64, owner=17)])
    assert run(lines)[0] == []


def test_lanes_must_resume_after_the_cut():
    failures = run(cut([hold(1, 32)], []))[0]
    assert any("did not resume" in f for f in failures), failures
    other_kind = run(cut([hold(1, 32)], [hold(1, 5, kind="receive_floor", lane=2)]))[0]
    assert any("did not resume" in f for f in other_kind), other_kind


def test_cut_evidence_required():
    assert any("never reached" in f for f in run([hold(1, 16)])[0])
    assert any("port never lost" in f for f in run([hold(1, 16), f"{w.TARGET} n=1"])[0])
    assert any("power-on" in f for f in run(cut([hold(1, 16)], [hold(1, 32)], reason=3))[0])


def test_paths_that_only_log_stay_in_the_record():
    def logged(n, value, **k):
        return hold(n, value, **k).replace("hold_ms=8000", "hold_ms=0")

    assert w.parse_hold(logged(1, 48))["hold_ms"] == 0
    assert not w.matches(w.parse_hold(logged(1, 48)), "group_qr_pair", "send_counter", "committed")
    introduced = {"path": "group_introduced", "owner": 500007}
    ok = cut([logged(1, 48), hold(2, 256, **introduced)], [logged(1, 64), hold(2, 256, path="group_introduced",
                                                                               owner=500008)])
    assert run(ok)[0] == [], run(ok)
    # A fault on a path that only logs is still found.
    bad = cut([logged(1, 48), hold(2, 256, **introduced)], [logged(1, 48), hold(2, 512, **introduced)])
    assert any("send counter reserved again: group_qr_pair" in f for f in run(bad)[0]), run(bad)


def test_parse_matches_firmware_format():
    firmware = Path(__file__).resolve().parents[2] / "firmware/targets/heltec_v4_bench/main/f12_cut_hold.cpp"
    text = firmware.read_text(encoding="utf-8")
    assert '"F12CUT HOLD n=%" PRIu32 " path=%s owner=%u lane=%u slot=%u kind=%s step=%s value=%" PRIu64' in text
    app = (Path(__file__).resolve().parents[2] / "firmware/targets/heltec_v4_bench/main/app_main.cpp").read_text(
        encoding="utf-8")
    assert '"boot reset_reason=%u"' in app
    main = Path(__file__).resolve().parents[2] / "firmware/targets/heltec_v4_bench/main"
    assert '"fresh session committed epoch=%lu' in (main / "board_messaging_runtime.cpp").read_text(encoding="utf-8")
    assert '"chat lanes claimed generation=%llu"' in (main / "board_direct_runtime.cpp").read_text(encoding="utf-8")
    parsed = w.parse_hold(hold(7, 48, "body", "group_introduced", "receive_floor", 3, 0))
    assert parsed == {"n": 7, "path": "group_introduced", "owner": 0, "lane": 3, "slot": 0,
                      "kind": "receive_floor", "step": "body", "value": 48, "hold_ms": 8000}
    assert w.matches(parsed, "group_introduced", "receive_floor", "body", 3)
    assert not w.matches(parsed, "group_introduced", "receive_floor", "committed")


def main():
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    for test in tests:
        test()
        print("PASS:", test.__name__)
    print(f"{len(tests)} F12 cut watch groups passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
