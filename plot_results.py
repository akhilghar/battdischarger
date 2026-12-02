import pandas as pd
import numpy as np
import matplotlib.pyplot as plt

#df0 = pd.read_csv('test1.csv')
df = pd.read_csv('results_compiled.csv')
#old_data = df0.to_numpy()
data = df.to_numpy()

# Find where test1 and test2 break to stitch files together
csv_break = 53423

time = data[:, 1].astype(float)
time[csv_break:] = time[csv_break:] + (csv_break + 781)  # Adjust time for test2 (781 s logging gap)
voltage_cell1 = 0.5 * data[:, 3].astype(float)
print(voltage_cell1.shape)
voltage_cell2 = 0.5 * data[:, 4].astype(float)
v_nom = 3.7
v_safe = 2.0

SKIP_START_S = 300   # first ~3 min of cell 2 had a loose sense connection


def smooth(t, v, bin_s=60, window=15):
    s = pd.Series(v, index=pd.to_timedelta(t, unit='s'))
    r = s.resample(f'{bin_s}s').median().interpolate()
    r = r.rolling(window, center=True, min_periods=1).mean()
    return r.index.total_seconds().to_numpy(), r.to_numpy()


def find_elbow(x_data, y_data):
    xs, ys = smooth(x_data, y_data)
    dy = np.gradient(ys, xs)
    i_steep = np.argmin(dy)                      # steepest part of the drop

    x = xs[:i_steep + 1]
    y = ys[:i_steep + 1]
    xn = (x - x[0]) / (x[-1] - x[0])
    yn = (y - y[-1]) / (y[0] - y[-1])
    chord = yn[0] + (yn[-1] - yn[0]) * xn
    k = np.argmax(yn - chord)
    return xs, ys, x[k], y[k]


mask = time >= SKIP_START_S
ts1, vs1, elbow_time_1, elbow_voltage_1 = find_elbow(time[mask], voltage_cell1[mask])
ts2, vs2, elbow_time_2, elbow_voltage_2 = find_elbow(time[mask], voltage_cell2[mask])

print(f"Elbow Point for Cell 1 Voltage: ({elbow_time_1/3600.0:.0f} h, {elbow_voltage_1:.3f} V)")
print(f"Elbow Point for Cell 2 Voltage: ({elbow_time_2/3600.0:.0f} h, {elbow_voltage_2:.3f} V)")

plt.figure(figsize=(10, 6))
plt.plot(time/3600.0, voltage_cell1, label='Cell 1 Voltage', color='blue')
plt.plot(time/3600.0, voltage_cell2, label='Cell 2 Voltage', color='orange')
plt.plot([0, time[-1]/3600.0], [v_nom, v_nom], 'r--', label='Nominal Voltage Threshold')
plt.plot([0, time[-1]/3600.0], [v_safe, v_safe], 'g--', label='Safe Voltage Threshold')
plt.plot(elbow_time_1/3600.0, elbow_voltage_1, 'ko', label=f'Elbow Cell 1 ({elbow_time_1/3600.0:.0f} h, {elbow_voltage_1:.3f} V)')
plt.plot(elbow_time_2/3600.0, elbow_voltage_2, 'mo', label=f'Elbow Cell 2 ({elbow_time_2/3600.0:.0f} h, {elbow_voltage_2:.3f} V)')

plt.title('Cell Voltages Over Time')
plt.xlabel('Time (h)')
plt.ylabel('Voltage (V)')
plt.legend()
plt.grid()
plt.savefig('cell_voltages_plot.png')

# Discharge rate from the smoothed curves (more readable than raw curvature)
plt.figure()
plt.plot(ts1, -3600 * np.gradient(vs1, ts1), label='Cell 1', color='blue')
plt.plot(ts2, -3600 * np.gradient(vs2, ts2), label='Cell 2', color='orange')
plt.axvline(elbow_time_1/3600.0, color='k', linestyle=':', label=f'Elbow Cell 1 ({elbow_time_1/3600.0:.0f} h, {elbow_voltage_1:.3f} V)')
plt.axvline(elbow_time_2/3600.0, color='m', linestyle=':', label=f'Elbow Cell 2 ({elbow_time_2/3600.0:.0f} h, {elbow_voltage_2:.3f} V)')
plt.title('Voltage Drop Rate Over Time')
plt.xlabel('Time (h)')
plt.ylabel('Voltage drop rate (V/h)')
plt.legend()
plt.grid()
plt.savefig('discharge_rate_plot.png')