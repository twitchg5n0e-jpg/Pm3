#!/usr/bin/env bash
# Startet den ganzen Pruefstand (nur auf dem Raspberry Pi 4 am Pruefstand ausfuehren!):
#   - Webserver mit Kamera und Linienerkennung (webserver/server.py) im Hintergrund
#   - Steuerung (C++) im Vordergrund: Befehle gehen vom Handy oder hier im Terminal
# Beenden: Ctrl+C (stoppt beides)
set -euo pipefail
cd "$(dirname "$0")"

PROGRAMM=pruefstand

# --- 1. Steuerung bauen (ohne cmake direkt mit g++) ---
if command -v cmake >/dev/null; then
    cmake -S steuerung -B steuerung/build
    cmake --build steuerung/build -j --target "$PROGRAMM"
else
    mkdir -p steuerung/build
    g++ -std=c++17 -O2 -Wall -Wextra -pthread -Isteuerung/src \
        $(find steuerung/src -name '*.cpp') -o "steuerung/build/$PROGRAMM"
fi

# --- 2. Python-Umgebung (beim ersten Mal und wenn sich LineDetection/requirements.txt geaendert hat) ---
if [ ! -f venv/.fertig ] || [ LineDetection/requirements.txt -nt venv/.fertig ] \
   || ! venv/bin/python -c "import matplotlib" 2>/dev/null; then
    python3 -m venv venv
    venv/bin/pip install --upgrade pip
    venv/bin/pip install aiohttp matplotlib -r LineDetection/requirements.txt   # matplotlib: Diagramme (PDF)
    touch venv/.fertig
fi

# --- 3. Zertifikat fuer HTTPS (Safari gibt die Kamera nur ueber HTTPS frei) ---
if [ ! -f cert.pem ]; then
    openssl req -x509 -newkey rsa:2048 -nodes -days 365 \
        -keyout key.pem -out cert.pem -subj "/CN=pruefstand"
fi

# --- 4. Webserver im Hintergrund, wird beim Beenden mitgestoppt ---
venv/bin/python -u webserver/server.py &   # -u: Meldungen sofort, auch wenn die Ausgabe in eine Datei geht
WEBSERVER=$!
trap 'kill $WEBSERVER 2>/dev/null' EXIT

# Alle Adressen zeigen: das Handy erreicht den Pi nur ueber ein Netz, in dem es selbst ist
# (WLAN/LAN, oder 172.20.10.x wenn das iPhone per USB als Hotspot am Pi haengt)
for ip in $(hostname -I); do
    case "$ip" in *:*) continue ;; esac      # IPv6 weglassen
    echo "Handy: https://$ip:8443"
done

# --- 5. Steuerung (CSV-Dateien landen in daten/messungen/) ---
"steuerung/build/$PROGRAMM"
