#!/usr/bin/env python3
"""Local UART service, no MQTT, no implicit switching or firmware reset.

Examples:
  python3 tools/panellog_uart.py /dev/ttyUSB0 status
  python3 tools/panellog_uart.py /dev/ttyUSB0 raw --repeat 1 > samples.jsonl
  python3 tools/panellog_uart.py /dev/ttyUSB0 get_cal > calibration.json
"""
import argparse
import json
import sys
import time
from pathlib import Path

def request(port, command, timeout=4.0, debug=False):
    port.reset_input_buffer()
    port.write((command + "\r\n").encode("ascii"))
    port.flush()
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        line = port.readline().decode("utf-8", errors="replace").strip()
        try:
            doc = json.loads(line)
        except ValueError:
            if debug and line: print(line,file=sys.stderr)
            continue
        if isinstance(doc, dict):
            return doc
    raise TimeoutError(f"No JSON response for {command.split()[0]}")

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("port")
    p.add_argument("command", choices=("status","raw","get_cal","get_model","set_cal","set_model","arm","on","off","disarm","ack_fault","zigbee_status","zigbee_pair","zigbee_rejoin","zigbee_reset"))
    p.add_argument("argument", nargs="?")
    p.add_argument("--repeat", type=float, default=0, help="seconds between read requests")
    p.add_argument("--startup-delay", type=float, default=2.0)
    p.add_argument("--debug", action="store_true")
    args = p.parse_args()
    if args.repeat < 0 or (args.repeat and args.command not in ("status","raw")):
        p.error("--repeat is for status/raw only")
    cmd = args.command
    if cmd.startswith("set_"):
        if not args.argument:
            p.error("provide a complete JSON config file")
        obj = json.loads(Path(args.argument).read_text())
        cmd += " " + json.dumps(obj, separators=(",", ":"), allow_nan=False)
    elif cmd == "off":
        if not args.argument or not args.argument.isdigit() or not 30 <= int(args.argument) <= 600:
            p.error("off requires lease (30..600 seconds)")
        cmd += " " + args.argument
    elif args.argument:
        p.error("unexpected argument")
    import serial
    # Avoid automatically asserting DTR or RTS on boards using hand-operated boot pads.
    with serial.Serial(port=None, baudrate=115200, timeout=.3, write_timeout=1) as port:
        port.dtr = False
        port.rts = False
        port.port = args.port
        port.open()
        time.sleep(max(0,args.startup_delay))
        while True:
            doc = request(port, cmd, debug=args.debug)
            print(json.dumps(doc, ensure_ascii=False, allow_nan=False), flush=True)
            if doc.get("result", "ESP_OK") != "ESP_OK":
                return 1
            if not args.repeat:
                return 0
            time.sleep(args.repeat)

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, TimeoutError) as exc:
        print(exc, file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        pass
