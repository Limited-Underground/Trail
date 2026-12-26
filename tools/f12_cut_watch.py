"""F12 B12 power-cut bench helper for the Heltec V4 F12 cut image (OPENTRAIL_F12_CUT_TEST).

The cut image logs one line after every send counter or receive floor write and holds there:
  F12CUT HOLD n=<seq> path=<path> owner=<o> lane=<l> slot=<s> kind=<kind> step=<body|committed> value=<v> hold_ms=<ms>
Built with OPENTRAIL_F12_CUT_INTRODUCED_ONLY it waits on group_introduced only; the other paths log hold_ms=0.

watch: copies the board's serial output to a log file. When a HOLD line matches the chosen cut point it
prints CUT POWER NOW and beeps; the operator unplugs that board's USB during the hold. The watcher keeps
the log going: it notes the lost port, reopens it when the board is plugged back in, and records the boot.
check: reads a log and applies the B12 rule (exit 0 = pass, 1 = fail):
  - the chosen cut point was reached and the board then booted from power on (reset_reason=1);
  - on the group pair lanes (keys kept across restarts, D-179) committed send counters only go up
    (no counter is reserved twice) and committed receive floors never go down;
  - on packet lanes (paired-device link, direct chats) the same, except that a series may start lower
    after a restart when the log shows a rekey in between (a new key epoch starts new lanes);
  - after the power-on boot, a committed write of the same path and kind appears (the lanes resumed).
Nothing secret is in the log. Usage:
  python tools/f12_cut_watch.py watch --port COM10 --log <file> --path group_qr_pair --kind send_counter --step committed
  python tools/f12_cut_watch.py check --log <file>
"""
import argparse
import re
import sys
import time

HOLD = re.compile(r"F12CUT HOLD n=(\d+) path=(\w+) owner=(\d+) lane=(\d+) slot=(\d+) kind=(\w+) step=(\w+) "
                  r"value=(\d+)(?: hold_ms=(\d+))?")
BOOT = re.compile(r"boot reset_reason=(\d+)")
TARGET = "F12WATCH TARGET"
LOST = "F12WATCH PORT LOST"
KEPT_PATHS = {"group_qr_pair", "group_introduced"}
POWER_ON = 1  # ESP_RST_POWERON
# A new key epoch starts new lanes: the paired-device link and direct chats rekey after every restart.
REKEY = re.compile(r"fresh session committed epoch=|chat lanes claimed generation=")


def parse_hold(line):
    m = HOLD.search(line)
    if not m:
        return None
    n, path, owner, lane, slot, kind, step, value, hold_ms = m.groups()
    return {"n": int(n), "path": path, "owner": int(owner), "lane": int(lane), "slot": int(slot),
            "kind": kind, "step": step, "value": int(value), "hold_ms": None if hold_ms is None else int(hold_ms)}


def matches(hold, path, kind, step, lane=None):
    # hold_ms=0: logged only, the board did not wait there, so it is no place to cut.
    return (hold["hold_ms"] != 0 and hold["path"] == path and hold["kind"] == kind and hold["step"] == step and
            (lane is None or hold["lane"] == lane))


def check(lines):
    """Returns (failures, notes) for one board's log."""
    failures, notes = [], []
    boot = 0
    target = None            # the HOLD the cut was made at
    lost_after_target = False
    cut_boot = None          # boot number of the power-on boot after the cut
    rekeyed_since = set()    # boots after which a rekey line was seen
    resumed = False          # a committed write on the cut path and kind after the cut boot
    last = {}  # (path, owner, lane, kind) -> (value, boot)
    previous_hold = None
    for line in lines:
        if TARGET in line:
            target = previous_hold
            continue
        if LOST in line and target:
            lost_after_target = True
            continue
        b = BOOT.search(line)
        if b:
            boot += 1
            if lost_after_target and cut_boot is None and int(b.group(1)) == POWER_ON:
                cut_boot = boot
            continue
        if REKEY.search(line):
            rekeyed_since.add(boot)
            continue
        hold = parse_hold(line)
        if not hold:
            continue
        previous_hold = hold
        if hold["step"] != "committed":
            continue
        key = (hold["path"], hold["owner"], hold["lane"], hold["kind"])
        value = hold["value"]
        if (cut_boot is not None and boot >= cut_boot and target and
                (hold["path"], hold["kind"]) == (target["path"], target["kind"])):
            resumed = True
        if key in last:
            previous, previous_boot = last[key]
            grows = value > previous if hold["kind"] == "send_counter" else value >= previous
            if not grows:
                name = "/".join(str(k) for k in key)
                rekeyed = any(previous_boot <= k <= boot for k in rekeyed_since)
                if hold["path"] in KEPT_PATHS or previous_boot == boot or not rekeyed:
                    what = "send counter reserved again" if hold["kind"] == "send_counter" else "receive floor lowered"
                    failures.append(f"{what}: {name} {previous} then {value} (n={hold['n']})")
                else:
                    notes.append(f"new series after a restart and rekey: {name} {previous} then {value} "
                                 f"(n={hold['n']})")
        last[key] = (value, boot)
    if not target:
        failures.append("the chosen cut point was never reached")
    elif not lost_after_target:
        failures.append("no power cut recorded after the cut point (port never lost)")
    elif cut_boot is None:
        failures.append("no power-on boot after the cut (reset_reason=1 missing)")
    elif not resumed:
        failures.append(f"no {target['path']} {target['kind']} write completed after the power came back "
                        "(the lanes did not resume: send a text and log again)")
    return failures, notes


def watch(port, log_path, path, kind, step, lane, beep=True):
    import serial  # pyserial, from the ESP-IDF Python environment

    def note(f, text):
        stamped = f"{time.strftime('%H:%M:%S')} {text}"
        print(stamped, flush=True)
        f.write(stamped + "\n")
        f.flush()

    def open_port():
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = port, 115200, 0.2
        s.dtr = False  # never reset the board by opening the port
        s.rts = False
        s.open()
        return s

    with open(log_path, "a", encoding="utf-8") as f:
        note(f, f"F12WATCH START port={port} cut={path}/{kind}/{step}" + (f" lane={lane}" if lane is not None else ""))
        s, armed, buffer = None, True, b""
        while True:
            try:
                if s is None:
                    s = open_port()
                    note(f, "F12WATCH PORT OPEN")
                chunk = s.read(512)
            except (serial.SerialException, OSError):
                if s is not None:
                    note(f, LOST)
                    try:
                        s.close()
                    except Exception:
                        pass
                    s = None
                time.sleep(0.5)
                continue
            buffer += chunk
            while b"\n" in buffer:
                raw, buffer = buffer.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").rstrip("\r")
                f.write(line + "\n")
                f.flush()
                print(line, flush=True)
                hold = parse_hold(line)
                if armed and hold and matches(hold, path, kind, step, lane):
                    armed = False
                    note(f, f"{TARGET} n={hold['n']}")
                    print("\n" + "#" * 60 + "\n#  CUT POWER NOW: unplug this board's USB "
                          f"({(hold['hold_ms'] or 8000) / 1000:g} s window)\n" +
                          "#" * 60 + "\n", flush=True)
                    if beep and sys.platform == "win32":
                        import winsound
                        for _ in range(3):
                            winsound.Beep(1500, 250)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    w = sub.add_parser("watch")
    w.add_argument("--port", required=True)
    w.add_argument("--log", required=True)
    w.add_argument("--path", required=True, choices=["packet_lane", "direct_chat", "group_qr_pair", "group_introduced"])
    w.add_argument("--kind", required=True, choices=["send_counter", "receive_floor"])
    w.add_argument("--step", required=True, choices=["body", "committed"])
    w.add_argument("--lane", type=int)
    c = sub.add_parser("check")
    c.add_argument("--log", required=True)
    args = parser.parse_args(argv)
    if args.command == "watch":
        try:
            watch(args.port, args.log, args.path, args.kind, args.step, args.lane)
        except KeyboardInterrupt:
            return 0
        return 0
    with open(args.log, encoding="utf-8", errors="replace") as f:
        failures, notes = check(f.read().splitlines())
    for n in notes:
        print("note:", n)
    for failure in failures:
        print("FAIL:", failure)
    print("B12 check:", "FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
