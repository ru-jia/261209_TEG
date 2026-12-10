#!/usr/bin/env python3
"""
Save the nRF's serial CSV to a file, adding the Mac's clock time to every line.

Usage (Terminal, from the repo folder):
    pip install pyserial            # once
    python tools/serial_logger.py --port /dev/cu.usbmodem1101 --note "k0 baseline, cap A"

Writes data/<YYMMDD_HHMMSS>_<note>.csv. Lines starting with '#' are header/comments.
Every data line gets a leading column `clock` (local time, ISO format, to the millisecond),
so meter photos and thermocouple readings can be matched to CSV lines by time.
Stop with Ctrl-C; the file is flushed after every line, so nothing is lost.

Commands for the logger firmware (firmware/logger): type a command such as `mode fixed` or
`interval 5000` into this same terminal and press Enter, even while lines are scrolling. It is sent
to the nRF, and a `# >> <command>` line with the clock time is written to the CSV so every setting
change is on record. (Added 2026-12-10; the bring-up firmware ignores typed input.)
"""
import argparse
import datetime as dt
import pathlib
import re
import sys
import threading

import serial  # pyserial


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default="/dev/cu.usbmodem1101", help="nRF serial port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--note", default="run", help="short run description, used in the file name and header")
    ap.add_argument("--cap", default="", help="capacitor label, e.g. A")
    ap.add_argument("--c_farad", default="0.17 (cap A, measured 2026-12-10)", help="capacitance used for energy")
    ap.add_argument("--hotplate", default="", help="hot-plate level / setpoint")
    ap.add_argument("--meter", default="", help="where the meter is and its input resistance, e.g. 'g22, 10 MOhm'")
    ap.add_argument("--outdir", default="data")
    a = ap.parse_args()

    out = pathlib.Path(a.outdir)
    out.mkdir(parents=True, exist_ok=True)
    stamp = dt.datetime.now().strftime("%y%m%d_%H%M%S")
    slug = re.sub(r"[^A-Za-z0-9_-]+", "_", a.note).strip("_")[:40] or "run"
    path = out / f"{stamp}_{slug}.csv"

    with serial.Serial(a.port, a.baud, timeout=2) as ser, open(path, "w", buffering=1) as f:
        f.write(f"# started {dt.datetime.now().isoformat(timespec='seconds')}\n")
        f.write(f"# note: {a.note}\n# capacitor: {a.cap}  C_F: {a.c_farad}\n")
        f.write(f"# hotplate: {a.hotplate}\n# meter: {a.meter}\n# port: {a.port}\n")
        print(f"logging to {path}  (Ctrl-C to stop)")
        header_written = False
        lock = threading.Lock()  # the reader loop and the typing thread both write to the file

        def forward_typed_commands():
            # Runs in the background: every line typed in the terminal goes to the nRF.
            for typed in sys.stdin:
                cmd = typed.strip()
                if not cmd:
                    continue
                ser.write((cmd + "\n").encode())
                with lock:
                    f.write(f"# >> {cmd}  (sent {dt.datetime.now().isoformat(timespec='milliseconds')})\n")

        threading.Thread(target=forward_typed_commands, daemon=True).start()
        try:
            while True:
                raw = ser.readline()
                if not raw:
                    continue
                line = raw.decode(errors="replace").strip()
                if not line:
                    continue
                with lock:
                    if line.startswith("#"):
                        f.write(line + "\n")
                    elif line.startswith("t_ms"):
                        if not header_written:
                            f.write("clock," + line + "\n")
                            header_written = True
                    else:
                        if not header_written:
                            # firmware header was printed before we connected; write a generic one
                            f.write("clock,<firmware columns>\n")
                            header_written = True
                        now = dt.datetime.now().isoformat(timespec="milliseconds")
                        f.write(f"{now},{line}\n")
                print(line)
        except KeyboardInterrupt:
            print(f"\nstopped; saved {path}")


if __name__ == "__main__":
    sys.exit(main())
