# ==========================================
# LineDetection - Version 2 (PCA)
# ==========================================
# Sucht in einem Bild zwei parallele, etwa gleich lange Linien
# und misst ihren senkrechten Abstand.
#
# Ablauf:
#   1. Binärbild mit fester Schwelle
#   2. Zusammenhängende Flächen (Connected Components)
#   3. Ausgleichsgerade je Fläche mittels PCA
#   4. Bestes Linienpaar (Parallelität, Länge, Überlappung)
#   5. Abstand in Pixel und mm
#
# Gehört zu config_alt/config2.py. Die Einstellungen werden direkt
# aus dieser Datei geladen, damit das Skript von jedem Ordner aus
# mit der passenden Konfiguration läuft (die aktuelle config.py
# gehört zu main.py und hat andere Parameter).
#
# Aufruf:
#   python main_alt/main2.py                 (Demo-Testbild)
#   python main_alt/main2.py --image bild.png

import cv2
import numpy as np
import argparse
import importlib.util
import os


def load_config():
    """Lädt config_alt/config2.py, unabhängig vom aktuellen Ordner."""

    base_folder = os.path.dirname(
        os.path.dirname(os.path.abspath(__file__))
    )

    config_path = os.path.join(
        base_folder, "config_alt", "config2.py"
    )

    spec = importlib.util.spec_from_file_location(
        "config2", config_path
    )

    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)

    return module


config = load_config()


def create_demo_image():
    """Erzeugt ein Testbild mit unterschiedlich langen und unregelmäßigen Linien."""

    image = np.ones((900, 1200), dtype=np.uint8) * 255

    # ==========================================
    # GESUCHTE LINIEN
    # Gemeinsamer Neigungswinkel ca. 6°
    # Leichte Unregelmäßigkeiten (wenige Pixel)
    # Zweite Linie ca. 15 % kürzer
    # ==========================================

    line1 = np.array([
        [120, 260],
        [270, 247],
        [420, 228],
        [570, 215],
        [720, 196],
        [870, 183]
    ], dtype=np.int32)

    line2 = np.array([
        [180, 448],
        [340, 434],
        [500, 414],
        [660, 400],
        [820, 381]
    ], dtype=np.int32)

    cv2.polylines(image, [line1], False, 0, 9)
    cv2.polylines(image, [line2], False, 0, 9)

    # ==========================================
    # STÖRLINIEN
    # Teilweise ähnliche Winkel
    # Unterschiedliche Längen
    # Keine Überschneidungen
    # ==========================================

    # 1. Lange Linie mit ähnlichem Winkel
    cv2.line(image, (100, 120), (850, 60), 0, 5)

    # 2. Lange Linie mit anderem Winkel
    cv2.line(image, (100, 550), (850, 680), 0, 5)

    # 3. Kurze Linie mit ähnlichem Winkel
    cv2.line(image, (900, 330), (1050, 315), 0, 6)

    # 4. Schräge Linie
    cv2.line(image, (100, 720), (350, 640), 0, 6)

    # 5. Vertikale Linie
    cv2.line(image, (1100, 100), (1100, 400), 0, 5)

    # 6. Horizontale Linie
    cv2.line(image, (500, 750), (850, 750), 0, 5)

    # 7. Kurze diagonale Linie
    cv2.line(image, (450, 480), (600, 520), 0, 5)

    # 8. Lange Linie mit leicht anderem Winkel
    cv2.line(image, (450, 840), (1000, 780), 0, 5)

    # 9. Kurze vertikale Linie
    cv2.line(image, (50, 300), (50, 430), 0, 5)

    # 10. Schräge Linie im rechten unteren Bereich
    cv2.line(image, (900, 550), (1100, 600), 0, 5)

    return image


def preprocess(image):
    """Erzeugt ein Binärbild (Linien = 255, Hintergrund = 0)."""

    if config.MODE == "BLACK_ON_WHITE":
        threshold_type = cv2.THRESH_BINARY_INV

    elif config.MODE == "WHITE_ON_BLACK":
        threshold_type = cv2.THRESH_BINARY

    else:
        raise ValueError(
            f"Unbekannter Kontrastmodus: {config.MODE}"
        )

    _, binary = cv2.threshold(
        image,
        config.THRESHOLD,
        255,
        threshold_type
    )

    return binary


def fit_line(xs, ys):
    """
    Bestimmt mittels PCA die Ausgleichsgerade einer Punktwolke.
    Gibt None zurück, wenn die Fläche keine Linie ist.
    """

    points = np.column_stack((xs, ys)).astype(np.float64)

    if len(points) < 2:
        return None

    # PCA / Hauptkomponentenanalyse
    center = np.mean(points, axis=0)
    centered = points - center

    covariance = np.cov(centered.T)

    eigenvalues, eigenvectors = np.linalg.eigh(covariance)

    direction = eigenvectors[:, np.argmax(eigenvalues)]

    # Richtungsvektor normieren
    direction /= np.linalg.norm(direction)

    normal = np.array([-direction[1], direction[0]])

    # Projektion auf die Linienrichtung
    along = centered @ direction

    # Projektion senkrecht zur Linie
    across = centered @ normal

    # Robuste Längenschätzung
    start = np.percentile(along, 1)
    end = np.percentile(along, 99)

    length = end - start

    # Dicke anhand der senkrechten Ausdehnung
    thickness = (
        np.percentile(across, 95)
        - np.percentile(across, 5)
    )

    if length < config.MIN_LINE_LENGTH:
        return None

    if thickness > config.MAX_LINE_THICKNESS:
        return None

    # Winkel in Grad (0° bis 180°, Bildkoordinaten: y nach unten)
    angle = np.degrees(
        np.arctan2(direction[1], direction[0])
    ) % 180

    # Endpunkte der Ausgleichsgeraden
    p1 = center + direction * start
    p2 = center + direction * end

    return {
        "center": center,
        "direction": direction,
        "normal": normal,
        "angle": angle,
        "length": length,
        "thickness": thickness,
        "p1": p1,
        "p2": p2
    }


def detect_lines(binary):
    """
    Erkennt zusammenhängende Linienbereiche.
    Bestimmt für jeden Bereich eine Ausgleichsgerade
    mittels PCA.
    """

    count, labels, stats, _ = (
        cv2.connectedComponentsWithStats(
            binary,
            connectivity=8
        )
    )

    candidates = []

    for label in range(1, count):

        area = stats[label, cv2.CC_STAT_AREA]

        if area < config.MIN_COMPONENT_AREA:
            continue

        # Nur das umschliessende Rechteck durchsuchen
        # (viel schneller als das ganze Bild bei grossen Fotos)
        x = stats[label, cv2.CC_STAT_LEFT]
        y = stats[label, cv2.CC_STAT_TOP]
        w = stats[label, cv2.CC_STAT_WIDTH]
        h = stats[label, cv2.CC_STAT_HEIGHT]

        roi = labels[y:y + h, x:x + w]

        ys, xs = np.nonzero(roi == label)

        line = fit_line(xs + x, ys + y)

        if line is not None:
            candidates.append(line)

    return candidates


def angle_difference(angle1, angle2):
    """Kleinster Winkel zwischen zwei ungerichteten Linien."""

    difference = abs(angle1 - angle2)

    return min(difference, 180 - difference)


def length_difference(line1, line2):
    """Relativer Längenunterschied (0 = gleich lang)."""

    length1 = line1["length"]
    length2 = line2["length"]

    return 1.0 - min(length1, length2) / max(length1, length2)


def common_direction(line1, line2):
    """Gemittelte Richtung zweier (fast) paralleler Linien."""

    direction1 = line1["direction"]
    direction2 = line2["direction"]

    # Beide Richtungsvektoren gleich ausrichten
    if np.dot(direction1, direction2) < 0:
        direction2 = -direction2

    direction = direction1 + direction2

    return direction / np.linalg.norm(direction)


def calculate_overlap_ratio(line1, line2):
    """
    Berechnet, wie stark sich zwei Linien
    entlang ihrer gemeinsamen Richtung überlappen
    (Anteil der kürzeren Linie).
    """

    direction = common_direction(line1, line2)

    # Endpunkte auf gemeinsame Richtung projizieren
    projections1 = [
        np.dot(line1["p1"], direction),
        np.dot(line1["p2"], direction)
    ]

    projections2 = [
        np.dot(line2["p1"], direction),
        np.dot(line2["p2"], direction)
    ]

    min1, max1 = min(projections1), max(projections1)
    min2, max2 = min(projections2), max(projections2)

    # Gemeinsame Länge
    overlap = max(
        0,
        min(max1, max2) - max(min1, min2)
    )

    # Länge der kürzeren Linie
    shorter_length = min(
        max1 - min1,
        max2 - min2
    )

    if shorter_length <= 0:
        return 0

    return overlap / shorter_length


def select_line_pair(candidates):
    """
    Sucht das am besten passende Linienpaar.

    Kriterien:
    1. Parallelität
    2. Ähnliche Linienlänge
    3. Überlappung in Linienrichtung

    Der Abstand zwischen den Linien wird nicht bewertet.
    """

    best_pair = None
    best_score = float("inf")

    for i in range(len(candidates)):

        for j in range(i + 1, len(candidates)):

            line1 = candidates[i]
            line2 = candidates[j]

            # 1. Parallelität
            angle_diff = angle_difference(
                line1["angle"],
                line2["angle"]
            )

            if angle_diff > config.MAX_ANGLE_DIFFERENCE:
                continue

            angle_score = (
                angle_diff / config.MAX_ANGLE_DIFFERENCE
            )

            # 2. Ähnliche Linienlänge
            length_diff = length_difference(line1, line2)

            if length_diff > config.MAX_LENGTH_DIFFERENCE:
                continue

            length_score = (
                length_diff / config.MAX_LENGTH_DIFFERENCE
            )

            # 3. Überlappung
            overlap_ratio = calculate_overlap_ratio(
                line1, line2
            )

            if overlap_ratio < config.MIN_OVERLAP_RATIO:
                continue

            overlap_score = 1.0 - overlap_ratio

            # 4. Gesamtbewertung (0 = perfekt)
            score = (
                config.ANGLE_WEIGHT * angle_score
                + config.LENGTH_WEIGHT * length_score
                + config.OVERLAP_WEIGHT * overlap_score
            )

            if score < best_score:

                best_score = score
                best_pair = (line1, line2)

    return best_pair


def calculate_distance(line1, line2):
    """Berechnet den senkrechten Abstand der Linienmittelpunkte."""

    direction = common_direction(line1, line2)

    normal = np.array([-direction[1], direction[0]])

    # Differenz der Linienmittelpunkte
    center_difference = (
        line2["center"] - line1["center"]
    )

    distance_pixels = abs(
        np.dot(center_difference, normal)
    )

    distance_mm = (
        distance_pixels * config.MM_PER_PIXEL
    )

    return distance_pixels, distance_mm


def to_point(values):
    """Wandelt einen Vektor in einen ganzzahligen Bildpunkt um."""

    return tuple(int(v) for v in np.round(values))


def draw_results(image, candidates, selected_pair, distance_mm=None):
    """
    Zeichnet alle Kandidaten (gelb), das gewählte Paar
    (grün / blau), die Mittelpunkte (rot) und den Abstand.
    """

    result = cv2.cvtColor(
        image,
        cv2.COLOR_GRAY2BGR
    )

    # Strichstärke an die Bildgrösse anpassen
    scale = max(1, round(max(image.shape) / 1200))

    # Alle gefundenen Kandidaten gelb darstellen
    for line in candidates:

        cv2.line(
            result,
            to_point(line["p1"]),
            to_point(line["p2"]),
            (0, 255, 255),
            2 * scale
        )

    if selected_pair is not None:

        colors = [(0, 255, 0), (255, 0, 0)]

        for line, color in zip(selected_pair, colors):

            cv2.line(
                result,
                to_point(line["p1"]),
                to_point(line["p2"]),
                color,
                3 * scale
            )

            cv2.circle(
                result,
                to_point(line["center"]),
                5 * scale,
                (0, 0, 255),
                -1
            )

        if distance_mm is not None:

            cv2.putText(
                result,
                f"Abstand: {distance_mm:.2f} mm",
                (20 * scale, 40 * scale),
                cv2.FONT_HERSHEY_SIMPLEX,
                1.0 * scale,
                (0, 0, 255),
                2 * scale
            )

    return result


def show_images(images):
    """
    Zeigt die Bilder an (verkleinert, falls grösser als der
    Bildschirm). Ohne Bildschirm (z.B. Raspberry Pi über SSH)
    wird die Anzeige übersprungen.
    """

    max_size = 1000

    try:

        for title, image in images:

            factor = min(1.0, max_size / max(image.shape[:2]))

            if factor < 1.0:
                image = cv2.resize(
                    image, None, fx=factor, fy=factor,
                    interpolation=cv2.INTER_AREA
                )

            cv2.imshow(title, image)

        cv2.waitKey(0)
        cv2.destroyAllWindows()

    except cv2.error:

        print("Anzeige nicht möglich (kein Bildschirm), übersprungen.")


def main():

    parser = argparse.ArgumentParser(
        description="Linienpaar erkennen und Abstand messen (Version 2)"
    )

    parser.add_argument(
        "--image",
        type=str,
        default=None,
        help="Pfad zum Eingabebild (ohne Angabe: Demo-Testbild)"
    )

    args = parser.parse_args()

    os.makedirs(config.OUTPUT_FOLDER, exist_ok=True)

    # Bild laden oder Testbild erzeugen
    if args.image is None:

        image = create_demo_image()

        cv2.imwrite(
            os.path.join(config.OUTPUT_FOLDER, "demo_input.png"),
            image
        )

    else:

        image = cv2.imread(
            args.image,
            cv2.IMREAD_GRAYSCALE
        )

        if image is None:
            raise FileNotFoundError(
                f"Bild konnte nicht geladen werden: {args.image}"
            )

    # Bildverarbeitung
    binary = preprocess(image)

    candidates = detect_lines(binary)

    print(f"\nGefundene Linienkandidaten: {len(candidates)}")

    selected_pair = select_line_pair(candidates)

    distance_mm = None

    if selected_pair is None:

        print("Kein passendes Linienpaar gefunden.")

    else:

        line1, line2 = selected_pair

        distance_px, distance_mm = calculate_distance(
            line1, line2
        )

        angle_diff = angle_difference(
            line1["angle"],
            line2["angle"]
        )

        length_diff = length_difference(line1, line2)

        overlap_ratio = calculate_overlap_ratio(
            line1, line2
        )

        print("\nErkanntes Linienpaar:")
        print(f"Linie 1 Winkel: {line1['angle']:.2f}°")
        print(f"Linie 2 Winkel: {line2['angle']:.2f}°")
        print(f"Winkeldifferenz: {angle_diff:.2f}°")
        print(f"Längendifferenz: {length_diff * 100:.2f}%")
        print(f"Überlappung: {overlap_ratio * 100:.2f}%")

        print(f"\nAbstand: {distance_px:.2f} Pixel")
        print(f"Abstand: {distance_mm:.2f} mm")

    result = draw_results(
        image,
        candidates,
        selected_pair,
        distance_mm
    )

    cv2.imwrite(
        os.path.join(config.OUTPUT_FOLDER, "result.png"),
        result
    )

    if config.SHOW_INTERMEDIATE_IMAGES:

        show_images([
            ("Original", image),
            ("Binary", binary),
            ("Line Detection", result)
        ])


if __name__ == "__main__":
    main()
