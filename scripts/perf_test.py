"""Benchmark the CYD firmware over USB serial.

Needs a firmware built with the counters from SpotifyDiyThing/perfStats.h:

    PLATFORMIO_BUILD_FLAGS=-DPERF_STATS pio run -e cyd -t upload

Then, with music playing on the Spotify account (the script toggles play /
pause and skips one track forward and back, so it changes what you hear):

    python scripts/perf_test.py COM3 --out before.json
    python scripts/perf_test.py --compare before.json after.json

Runs a fixed scenario (player, play / pause, skipping with cover downloads,
the Spotify page of the menu, each screensaver), reads the device's "PERF"
report after each phase and saves all of it as JSON. The port is opened
with DTR and RTS off, so the board is not reset.
"""

import argparse
import json
import re
import sys
import threading
import time

PHASES = [
    # name, seconds measured, commands sent first (with a pause after each),
    # whether the commands' own work is part of the measurement
    ("player", 30, [], True),
    ("play_pause", 14, ["toggle", "toggle", "toggle", "toggle"], True),
    ("skip", 16, ["next", "prev"], True),
    ("devices_page", 12, ["devices"], True),
    ("ss_shapes", 12, ["close", "pause", "ss0"], False),
    ("ss_arcade", 12, ["ss1"], False),
    ("ss_memory", 12, ["ss2"], False),
    ("player_again", 12, ["wake", "play"], True),
]
COMMAND_GAP = {"toggle": 3.0, "pause": 3.0, "play": 3.0, "next": 7.0, "prev": 7.0}

TIMER_RE = re.compile(r"PERF timer (\w+) n=(\d+) avg_us=(\d+) max_us=(\d+) total_ms=(\d+)")


class Device:
    def __init__(self, port):
        import serial  # pyserial

        self.serial = serial.Serial()
        self.serial.port = port
        self.serial.baudrate = 115200
        self.serial.timeout = 0.05
        self.serial.dtr = False  # set before open: no reset
        self.serial.rts = False
        self.serial.open()
        self.lines = []
        self.lock = threading.Lock()
        self.stop = False
        self.thread = threading.Thread(target=self._read, daemon=True)
        self.thread.start()

    def _read(self):
        partial = b""
        while not self.stop:
            data = self.serial.read(512)
            if not data:
                continue
            partial += data
            *complete, partial = partial.split(b"\n")
            with self.lock:
                self.lines += [line.decode(errors="replace").strip() for line in complete]

    def send(self, command):
        self.serial.write((command + "\n").encode())

    def wait_for(self, predicate, timeout):
        """Returns the lines read since the call once one matches predicate."""
        with self.lock:
            start = len(self.lines)
        deadline = time.time() + timeout
        while time.time() < deadline:
            with self.lock:
                new = self.lines[start:]
            if any(predicate(line) for line in new):
                return new
            time.sleep(0.05)
        raise TimeoutError("no answer from the device (is it a PERF_STATS build?)")

    def report(self):
        self.send("perf")
        lines = self.wait_for(lambda l: l == "PERF end", 5)
        block = lines[max(i for i, l in enumerate(lines) if l.startswith("PERF window")):]
        result = {"timers": {}}
        for line in block:
            m = TIMER_RE.match(line)
            if m:
                name, n, avg, mx, total = m.groups()
                result["timers"][name] = {"n": int(n), "avg_us": int(avg), "max_us": int(mx), "total_ms": int(total)}
            elif line.startswith("PERF window"):
                result["window_ms"] = int(line.split("=")[1])
            elif line.startswith("PERF heap"):
                result["heap"] = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
            elif line.startswith("PERF net"):
                result["net"] = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
            elif line.startswith("PERF stack"):
                result["stack"] = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
        return result

    def close(self):
        self.stop = True
        self.thread.join()
        self.serial.close()


def run(port):
    device = Device(port)
    try:
        device.send("playing")
        line = device.wait_for(lambda l: l.startswith("PERF playing"), 5)[-1]
        if not line.endswith("1"):
            print("Nothing playing: starting playback")
            device.send("toggle")
            time.sleep(5)
        device.send("close")
        device.send("wake")
        time.sleep(2)
        device.report()  # discard: starts a fresh window

        results = {}
        for name, seconds, commands, measure_commands in PHASES:
            print(f"{name} ({seconds} s)", flush=True)
            started = time.time()
            for command in commands:
                device.send(command)
                time.sleep(COMMAND_GAP.get(command, 1.0))
            if not measure_commands:
                time.sleep(1.0)  # let it settle (e.g. the screensaver's first frames)
                device.report()  # discard: measure from here
                started = time.time()
            time.sleep(max(0.0, seconds - (time.time() - started)))
            results[name] = device.report()
        return results
    finally:
        device.close()


def key_numbers(phase):
    """The numbers shown in the summary for one phase."""
    t = phase["timers"]
    window_s = phase["window_ms"] / 1000
    loop = t["loop"]
    numbers = {
        "loops/s": loop["n"] / window_s,
        "loop avg us": loop["avg_us"],
        "loop max ms": loop["max_us"] / 1000,
        "busy %": 100 * loop["total_ms"] / phase["window_ms"],
        "min heap KB": phase["heap"]["min"] / 1024,
        "largest block KB": phase["heap"]["largest"] / 1024,
    }
    for name in ("progress", "track_text", "cover", "menu_draw", "redraw", "poll", "command", "image", "devices"):
        if t[name]["n"]:
            numbers[f"{name} avg ms"] = t[name]["avg_us"] / 1000
            numbers[f"{name} max ms"] = t[name]["max_us"] / 1000
    if t["ss_frame"]["n"]:
        numbers["ss fps"] = t["ss_frame"]["n"] / window_s
        numbers["ss frame avg ms"] = t["ss_frame"]["avg_us"] / 1000
        numbers["ss frame max ms"] = t["ss_frame"]["max_us"] / 1000
    if "net" in phase:
        numbers["new connections"] = phase["net"]["new"]
        numbers["reused connections"] = phase["net"]["reused"]
        numbers["dropped connections"] = phase["net"].get("dropped", 0)
    numbers["task stack free"] = phase["stack"]["task_free"]
    numbers["loop stack free"] = phase["stack"]["loop_free"]
    return numbers


def summary(results):
    for name, phase in results.items():
        print(f"\n[{name}]")
        for key, value in key_numbers(phase).items():
            print(f"  {key:22} {value:10.1f}")


def compare(before, after):
    for name in before:
        if name not in after:
            continue
        print(f"\n[{name}]{'before':>22}{'after':>11}{'change':>10}")
        a, b = key_numbers(before[name]), key_numbers(after[name])
        for key in a:
            if key not in b:
                continue
            change = f"{100 * (b[key] - a[key]) / a[key]:+.0f}%" if a[key] else ""
            print(f"  {key:22}{a[key]:10.1f}{b[key]:11.1f}{change:>10}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port", nargs="?", help="serial port, e.g. COM3 or /dev/ttyUSB0")
    parser.add_argument("--out", help="save the results as JSON")
    parser.add_argument("--compare", nargs=2, metavar=("BEFORE", "AFTER"), help="compare two saved runs")
    args = parser.parse_args()

    if args.compare:
        with open(args.compare[0]) as f1, open(args.compare[1]) as f2:
            compare(json.load(f1), json.load(f2))
        return
    if not args.port:
        parser.error("give a serial port, or --compare")
    results = run(args.port)
    summary(results)
    if args.out:
        with open(args.out, "w") as f:
            json.dump(results, f, indent=1)
        print(f"\nsaved {args.out}")


if __name__ == "__main__":
    sys.exit(main())
