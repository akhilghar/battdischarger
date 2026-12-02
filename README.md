# Code for Battery Discharger Project

To run, flash `battery_voltage_logger.ino` onto an Arduino Uno, and make sure your batteries are hooked up to A0/A1 and respective GNDs. **DO NOT OPEN THE SERIAL MONITOR.** Instead, run using the following step-by-step guidelines.

## Windows Powershell
```powershell
python -m venv venv
Set-ExecutionPolicy -Scope Process -ExecutionPolicy RemoteSigned
.\venv\Scripts\Activate.ps1
pip install pyserial matplotlib numpy pandas
python serial_to_csv.py COM(portNumber) results_compiled.csv
```

## Debian Linux
```bash
python -m venv venv
source venv/bin/activate
pip install pyserial matplotlib numpy pandas
python serial_to_csv.py dev/ttyUSB(portNumber) results_compiled.csv
```

After you are done collecting data, type `CTRL+C` to interrupt the process, and then run ```plot_results.py``` to get visualized data.