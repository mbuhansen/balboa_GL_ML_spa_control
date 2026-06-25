#!/usr/bin/env python3
"""
Capture raw spa bus messages for checksum reverse-engineering.

Flash the firmware with `#define CAPTURE_MODE` enabled (sensor.cpp config section),
then run this script on a PC on the same network. It connects to the ESP's telnet
port and logs every "CAP:<hex>" line (a full bus burst incl. the trailing checksum
byte) to a timestamped file.

Usage:
    python capture-checksum.py [host] [outfile]

    host     defaults to "hottub-sensor" (the mDNS name the firmware advertises)
    outfile  defaults to capture-<timestamp>.log

While it runs, exercise the tub from Home Assistant so many bytes change:
    - nudge Target Temp up/down by 0.5 several times
    - toggle Pump1, Pump2, Aux, Light
    - switch Mode (Standard / Economy / Sleep)
Each change varies the message bytes and gives more data to solve the checksum.
Let it run ~5 minutes, then stop with Ctrl+C and send the .log file back.
"""
import socket
import sys
import time

host = sys.argv[1] if len(sys.argv) > 1 else "hottub-sensor"
outfile = sys.argv[2] if len(sys.argv) > 2 else time.strftime("capture-%Y%m%d-%H%M%S.log")
port = 23

print(f"Connecting to {host}:{port} ...")
sock = socket.create_connection((host, port), timeout=10)
sock.settimeout(1.0)
print(f"Connected. Logging CAP: lines to {outfile}")
print("Exercise the tub (temp/pumps/light/mode), then Ctrl+C to stop.\n")

buf = b""
count = 0
with open(outfile, "w", encoding="utf-8") as f:
    try:
        while True:
            try:
                data = sock.recv(4096)
                if not data:
                    print("Connection closed by device.")
                    break
                buf += data
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    text = line.decode("ascii", "replace").strip()
                    if text.startswith("CAP:"):
                        f.write(text + "\n")
                        f.flush()
                        count += 1
                        if count % 20 == 0:
                            print(f"  {count} messages captured", end="\r")
            except socket.timeout:
                continue
    except KeyboardInterrupt:
        pass

print(f"\nDone. {count} messages saved to {outfile}")
