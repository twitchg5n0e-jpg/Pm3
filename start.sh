#!/usr/bin/env bash
# Startet den ganzen Pruefstand (nur auf dem Raspberry Pi 4 am Pruefstand ausfuehren!):
#   - Webserver mit Kamera und Linienerkennung (webserver/server.py) im Hintergrund
#   - Steuerung (C++) im Vordergrund: Befehle gehen vom Handy oder hier im Terminal
# Beenden: Ctrl+C (stoppt beides)
set -euo pipefail
cd "$(dirname "$0")"

PROGRAMM=pruefstand                              # Steuerung mit der echten Hardware
PI_IP=172.20.10.14                               # feste Adresse des Pi am iPhone-USB-Hotspot

# --- 1. Steuerung bauen (ohne cmake direkt mit g++) ---
if command -v cmake >/dev/null; then
    cmake -S steuerung -B steuerung/build
    cmake --build steuerung/build -j --target "$PROGRAMM"
else
    # Nur neu bauen, wenn sich am Code etwas geaendert hat (spart beim Hochfahren ca. 1 min)
    mkdir -p steuerung/build
    if [ ! -x "steuerung/build/$PROGRAMM" ] || \
       [ -n "$(find steuerung/src -newer "steuerung/build/$PROGRAMM" \( -name '*.cpp' -o -name '*.hpp' \) | head -1)" ]; then
        g++ -std=c++17 -O2 -Wall -Wextra -pthread -Isteuerung/src \
            $(find steuerung/src -name '*.cpp') -o "steuerung/build/$PROGRAMM"
    fi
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
    openssl req -x509 -newkey rsa:2048 -nodes -days 3650 \
        -keyout key.pem -out cert.pem -subj "/CN=$PI_IP" \
        -addext "subjectAltName=IP:$PI_IP,DNS:pruefstand.local"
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
# Im Hintergrund, aber mit dem Terminal als Eingabe (<&0): So kann diese Shell ein "kill" an start.sh an die
# Steuerung weitergeben. Liefe sie im Vordergrund, kaeme der trap erst nach ihrem Ende dran, und nach einem kill
# liefe die Steuerung ohne Webserver weiter (und bediente beim naechsten Start die Pins doppelt).
"steuerung/build/$PROGRAMM" <&0 &
STEUERUNG=$!
trap 'kill -TERM $STEUERUNG 2>/dev/null' INT TERM HUP
# Ein Signal beendet "wait" vorzeitig: dann weiter warten, bis die Steuerung den Test gespeichert hat und fertig ist
STATUS=0
wait $STEUERUNG || STATUS=$?
while kill -0 $STEUERUNG 2>/dev/null; do STATUS=0; wait $STEUERUNG || STATUS=$?; done
exit $STATUS
