import numpy as np
import matplotlib.pyplot as plt
import sys
from pathlib import Path

DATEI = Path(sys.argv[1])   # wie argv[1] in C
NAME = DATEI.stem           # "TPU_01"

HEADER_TOTAL_SIZE = 4
DELIMITER = ";"
DISTANCE_TO_HEADER = 1
HEADER_SIZE = 1

STRAIN_MIN_PERCENT = 0.5
STRAIN_MAX_PERCENT = 5.0


with open(DATEI) as f:      # Name aus der CSV als Text (loadtxt kann nur Zahlen)
    f.readline()
    name_csv = f.readline().strip().split(";")[3]

data = np.loadtxt(DATEI, delimiter=DELIMITER, skiprows=HEADER_TOTAL_SIZE)
start_parameters = np.loadtxt(DATEI, delimiter=DELIMITER, skiprows=DISTANCE_TO_HEADER, max_rows=HEADER_SIZE, usecols=(0, 1, 2))

L = start_parameters[0]
B = start_parameters[1]
T = start_parameters[2]

AREA = B * T


nr      = data[:, 0]
time    = data[:, 1]
delta_l = data[:, 2]
force   = data[:, 3]

stress = force / AREA
strain = delta_l * 100 / L

mask = (strain >= STRAIN_MIN_PERCENT) & (strain <= STRAIN_MAX_PERCENT)
strain_fit = strain[mask]
stress_fit = stress[mask]


slope, intercept = np.polyfit(strain_fit, stress_fit, 1)
a,b,c = np.polyfit(strain_fit,stress_fit,2)

stress_pred = slope * strain_fit + intercept          # Werte auf der Geraden

ss_res = np.sum((stress_fit - stress_pred) ** 2)
ss_tot = np.sum((stress_fit - np.mean(stress_fit)) ** 2)
r2 = 1 - ss_res / ss_tot

print(f"R² = {r2:.4f}")

E = slope * 100        # MPa pro % -> MPa
print(f"{NAME}: E = {E:.1f} MPa, R² = {r2:.4f}")


lin_stress = slope * strain_fit + intercept
quad_stress = a*strain_fit**2 + b*strain_fit + c

plt.plot(strain, stress)
plt.plot(strain_fit, lin_stress)
plt.plot(strain_fit, quad_stress)
plt.xlabel("Dehnung in %")
plt.ylabel("Spannung in MPa")
plt.show()



