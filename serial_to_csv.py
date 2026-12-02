#!/usr/bin/env python3
"""
Save the DualCellLogger serial output to a CSV file on the computer.

Setup (once):   pip install pyserial
Run:            python serial_to_csv.py COM5                      (Windows)
                python serial_to_csv.py /dev/cu.usbserial-110     (macOS)
                python serial_to_csv.py COM5 test1.csv            (choose a file name)
Run with no arguments to list the available ports.

Close the Arduino IDE Serial Monitor first: only one program can use the port.
Stop with Ctrl+C. Every row is saved to disk as it arrives.
Adds a pc_time column (the computer's clock) in front of the Arduino's columns.
"""
import sys
import datetime

import serial
from serial.tools import list_ports

BAUD = 115200  # must match Serial.begin() in the sketch
DEFAULT_HEADER = "sample,elapsed_s,cell1_V,cell2_V,vcc_V,below1,below2"


def main():
    if len(sys.argv) < 2:
        print("Usage: python serial_to_csv.py <port> [output.csv]")
        print("Available ports:")
        for p in list_ports.comports():
            print(f"  {p.device}  {p.description}")
        sys.exit(1)

    port = sys.argv[1]
    out_name = (sys.argv[2] if len(sys.argv) > 2 else
                datetime.datetime.now().strftime("cell_%Y%m%d_%H%M%S.csv"))

    # Opening the port resets most Uno/Nano boards, so the sketch restarts at sample 0.
    with serial.Serial(port, BAUD, timeout=2) as ser, open(out_name, "w", newline="") as f:
        print(f"Logging {port} to {out_name}. Press Ctrl+C to stop.")
        header_written = False
        try:
            while True:
                raw = ser.readline()
                if not raw:
                    continue
                line = raw.decode("ascii", errors="replace").strip()
                if not line:
                    continue
                print(line)

                if line.startswith("#"):            # status messages: screen only
                    continue
                if line.startswith("sample,"):      # the sketch's own header
                    if not header_written:
                        f.write("pc_time," + line + "\n")
                        header_written = True
                    continue
                if not line[0].isdigit():           # partial/garbled line
                    continue
                if not header_written:              # board did not reset: use default header
                    f.write("pc_time," + DEFAULT_HEADER + "\n")
                    header_written = True

                stamp = datetime.datetime.now().isoformat(timespec="seconds")
                f.write(stamp + "," + line + "\n")
                f.flush()
        except KeyboardInterrupt:
            print(f"\nStopped. Data saved in {out_name}")


if __name__ == "__main__":
    main()