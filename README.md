# Netgear Keepalive with M5Stack Atom Lite

The Atom Lite generates a small amount of network traffic once per minute and
uses its RGB LED to indicate the current connection status.

## LED indicators

- **Green:** Wi-Fi, internet access, and DNS are working
- **White pulse:** Keepalive check completed successfully
- **Orange:** First or second failure; no confirmed outage yet
- **Yellow:** The router is reachable, but the internet remains unavailable
  after three checks
- **Purple:** The internet is reachable, but DNS remains unavailable after
  three checks
- **Red:** Wi-Fi or the local router is unreachable
- **Pulsing blue:** Connecting to Wi-Fi

## Usage

Build and upload the firmware:

```sh
pio run --target upload
```

View diagnostic messages:

```sh
pio device monitor
```

Press `Ctrl+C` to close the serial monitor.

The check interval is configured as `CHECK_INTERVAL_MS` in `src/main.cpp`.
Wi-Fi credentials are stored locally in `include/secrets.h`. This file is
excluded from version control through `.gitignore`.

---

# Netgear-Keepalive mit M5Stack Atom Lite

Der Atom Lite erzeugt einmal pro Minute etwas Netzwerkverkehr und zeigt den
Verbindungszustand mit seiner RGB-LED an.

## LED-Anzeige

- **Grün:** WLAN, Internet und DNS funktionieren
- **Weißer Impuls:** Keepalive erfolgreich
- **Orange:** Erster oder zweiter Fehler; noch kein bestätigter Ausfall
- **Gelb:** Der Router ist erreichbar, aber das Internet bleibt nach drei
  Prüfungen unerreichbar
- **Violett:** Das Internet ist erreichbar, aber DNS bleibt nach drei Prüfungen
  gestört
- **Rot:** WLAN oder lokaler Router nicht erreichbar
- **Blau pulsierend:** WLAN-Verbindungsaufbau

## Bedienung

Firmware kompilieren und übertragen:

```sh
pio run --target upload
```

Diagnosemeldungen anzeigen:

```sh
pio device monitor
```

Den seriellen Monitor mit `Ctrl+C` beenden.

Das Prüfintervall steht in `src/main.cpp` als `CHECK_INTERVAL_MS`. Die
WLAN-Zugangsdaten befinden sich nur lokal in `include/secrets.h`. Die Datei
wird durch `.gitignore` von der Versionsverwaltung ausgeschlossen.
