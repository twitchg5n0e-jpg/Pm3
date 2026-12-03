import numpy as np
import matplotlib.pyplot as plt

DATEI = "Test.csv"
HEADER_TOTAL_SIZE = 4
DELIMITER = ";"
DISTANCE_TO_HEADER = 1
HEADER_SIZE = 1

STRAIN_MIN_PERCENT = 0.5
STRAIN_MAX_PERCENT = 5.0



data = np.loadtxt(DATEI, delimiter=DELIMITER, skiprows=HEADER_TOTAL_SIZE)
start_parameters = np.loadtxt(DATEI, delimiter=DELIMITER, skiprows=DISTANCE_TO_HEADER, max_rows=HEADER_SIZE, usecols=(0, 1, 2))

L = start_parameters[0]
B = start_parameters[1]
T = start_parameters[2]

AREA = B * T

length = len(data)
print(length)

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


print(slope)
print(intercept)

lin_stress = slope * strain_fit
quad_stress = a*strain_fit**2 + b*strain_fit + c

plt.plot(strain, stress)
plt.plot(strain_fit, lin_stress)
plt.plot(strain_fit, quad_stress)
plt.xlabel("Dehnung in %")
plt.ylabel("Spannung in MPa")
plt.show()



