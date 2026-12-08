# PanelLog Firmware – HW-Bring-up v0.2.0

ESP32-C6-WROOM-1-N4, ESP-IDF **v5.4.4**. Umsetzung der Phasen 1–4 gemäß Abschnitt 11 der [Firmware- und Integrationsspezifikation](../docs/firmware_requirements.md): Board-Bring-up, Messketten, lokale Zähler/Modell und vorbereitete Abschaltaktorik. Phase 5 ergänzt Zigbee/Z2M und OTA im Laborstand ([Anleitung und Protokoll](ZIGBEE.md)). Phase 6 (BatteryFlex) und Hardwareabnahme offen. Alle Messwerte und Konfiguration weiterhin über UART. Keine Hardwarefreigabe; zunächst ausschließlich getrennt vom PV-System am strombegrenzten Laboraufbau.

## Flashen und Diagnose (Linux-Workstation)

```bash
git clone -b v5.4.4 --depth 1 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf-v5.4.4
~/esp/esp-idf-v5.4.4/install.sh esp32c6
source ~/esp/esp-idf-v5.4.4/export.sh
git clone https://github.com/feliksdd/panellog.git
cd panellog/firmware
idf.py set-target esp32c6
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Bei vorhandenem Checkout erst `git pull`. Build benötigt außerdem CMake/Ninja, Python und Git (ESP-IDF-Installationsanleitung). Nur für eine neue, noch nicht kalibrierte Platine ggf. Flash vollständig löschen; reguläres Flashen erhält NVS. Exit Monitor Ctrl+]. USB ist nicht herausgeführt.

## Hardwarevertrag

| Funktion | GPIO | WROOM-Pad |
|---|---:|---:|
| Pt1000 ADC | 4 | 4 |
| NTC ADC | 5 | 5 |
| Versorgung ADC | 0 | 8 |
| Q1-Drain ADC | 1 | 9 |
| INA237 SDA/SCL | 6/7 | 6/7 |
| INA_ALERT (polling, Input) | 10 | 11 |
| SWITCH_OFF (active HIGH) | 18 | 16 |
| PGOOD | 19 | 17 |
| POA SDA/SCL | 22/23 | 20/21 |
| UART RX/TX | 17/16 | 24/25 |
| Boot-Strap HIGH / BOOT_N | 8/9 | 10/15 |

J4: Pin 1 3.3V-Pegelreferenz (nicht fremdspeisen), 2 Target-TX → Adapter-RX, 3 Target-RX ← Adapter-TX, 4 EN/RESET, 5 lokales GND, 6 BOOT_N. GPIO9 LOW halten, EN kurz zurücksetzen, GPIO9 loslassen. 115200 8N1, LF oder CR. Keine Verbindung von unterschiedlichen MPPT-Massen; isolierte Programmierung bei eingebautem Gerät. [Anwendung](../docs/anwendung.md), [Schaltung](../docs/schaltung.md).

## UART-Service

`help` zeigt die Befehle; Antworten JSON, Boot-/ESP-IDF-Logs können dazwischen erscheinen. `status` ist ein konsistenter RAM-Snapshot der zuletzt erfassten Kanäle mit Altersangaben, **kein** zeitgewichteter 10-s-Lernframe. `raw` zusätzlich ADC-Counts/mV, INA-Register, ADS1115-Counts und Fehlerstatistik. Ungültige Werte erscheinen als JSON null; nicht angeschlossener POA liefert keine künstliche Einstrahlung. Das Modell ist nominal/provisorisch bis Kalibrierung.

| Befehl | Funktion |
|---|---|
| status / raw | alle physikalischen/Modellwerte, Zustände, Rohwerte |
| get_cal / get_model | vollständigen persistenten Parametersatz lesen |
| set_cal {JSON} / set_model {JSON} | vollständigen Parametersatz mit erhöhter revision schreiben, NVS-Readback, atomare Aktivierung |
| arm | temporäre **Labor**-Schaltfreigabe für max. 600 s; nicht persistent |
| off 120 | OFF-Lease 30–600 s; nur armed, frische valide elektrische Messwerte, VDC >=18 V, PGOOD und gültiger Drain-ADC; 30 s nach ON |
| on / disarm | Freigabe, disarm beendet zusätzlich Laborfreigabe |
| ack_fault | Diagnose quittieren, wenn keine aktuelle Mismatch-Evidenz |

Bei Boot, Lease-Ablauf, Verlust PGOOD oder Ende der Laborfreigabe wird Q1 freigegeben (hardwareseitig Fail-ON). Wiederholtes OFF verlängert Lease ohne erneutes Schalten. OFF-Plausibilität: Vdrain >=0.35 × VDC und |I| <=0.15 A für 500 ms nach 100 ms; Mismatch nach 3 s widersprüchlicher Evidenz. ON verlangt niedrige Drainspannung; Zustände sind keine sichere Trennung. Kein PWM. Keine automatische Schaltfreigabe.

### Aufzeichnung auf dem Rechner

```bash
python3 -m venv .venv
. .venv/bin/activate
pip install pyserial
python3 tools/panellog_uart.py /dev/ttyUSB0 status
python3 tools/panellog_uart.py /dev/ttyUSB0 raw --repeat 1 > bringup.jsonl
```

Kalibrierung: vollständige JSON-Datei per get_cal exportieren, anhand Referenzmessung bearbeiten, revision um 1 erhöhen und set_cal mit Dateipfad senden. `calibrated`/ `poa_calibrated` erst nach Abgleich setzen. Die 4 ADC-Kanäle in JSON: 0=rail,1=drain,2=Pt1000,3=PCB-NTC. Offsetwerte in V, Gain dimensionslos; i_offset_v in V, poa_current_zero_uv in µV. Nicht zugleich den gleichen Strom-Gain in r_shunt **und** i_gain verrechnen. `poa_enabled=false` deaktiviert die optionale Messung ohne Fehlerflag. NVS enthält getrennte calibration/model-Datensätze mit CRC und Readback. Altes Modell bleibt aktiv bei ungültigem Write.

## Messkern und Zähler

- INA237 0x40, I²C 100 kHz, ADCRANGE=1, Triggered V/I/T, 1052µs × 16 Mittelung; 10 Hz. Register 0x3E Hersteller-ID (INA237 dokumentiert kein obligatorisches 0x3F Device-ID). Bei Fehler Neuinitialisierung/Bus-Reset.
- ADC Oneshot mit eFuse Curve-Fitting je Kanal, 16 Samples; kalibrierter rail/drain/PT/NTC. Pt1000 IEC 60751 inklusive negativer Temperaturen. PCB- und Zell-NTC: provisorische Beta-Näherung, bis exakte TDK-R/T-Tabellen übernommen und geprüft werden; in Status explizit als provisional markiert. Kein Genauigkeitsnachweis.
- POA ADS1115 0x48 auf separatem Open-Drain 25kHz-Bus, 475 SPS, 8 Shunt-Samples plus NTC/Rail. 200ms Abstand zwischen vollständigen Messungen; reale Rate messen. NACK/Timeout mit Backoff. Ref.-Zellen-Temp-Kompensation alpha nominal 0.000452/K.
- Lokales DC-Modell (400Wp, -0.0033/K, Schwachlicht 78.5W bei 200W/m²). Temperatur- und POA-Abhängigkeit, temperaturbereinigtes P und Modellquotient. Kein Lernen auf ESP.
- Trapezintegration, echte monotone Zeit, signed Nullkreuzung, 64-bit µWh/µAh/µWh/m² mit Restakkumulator, getrennte Vorwärts/Rückwärtsenergie, Einstrahlung, erwartete und geschätzte abgeschaltete Energie. 5 min oder 10 Wh, mind. 30 s, A/B-NVS-Snapshots mit CRC, counter_epoch und Boot-ID. Bei fehlender Versorgung keine Integration, mögliche letzte ungesicherte Energie geht verloren. Beschädigte Zähler werden nicht als gültige Null ausgegeben.
- FreeRTOS Tasks getrennt für elektrische Messung, Temperatur, POA, Modell, Speicher, UART und priorisierte Aktorik. Aktortask ohne I2C/NVS, 40ms Zielzyklus; Watchdog. Physische Timing-/Brownout-Tests ausstehend.

## Tests und Abnahme

```bash
bash tests/run.sh
idf.py build
```

Hosttests: IEC 60751, Teiler, NTC-Interpolation, PV-Modell-Golden-Vektoren, POA-Temperaturkorrektur, Integrationsgenauigkeit, Nulldurchgang, Gap, Lease, PGOOD, Rückmeldefehler, CRC. Sie simulieren keine reale Hardware. [Inbetriebnahme-Checkliste](BRINGUP.md) verwenden. Noch offen: exakte NTC-R/T-Kurven, Sensor-/Schalt-/Power-cut-Messungen, weitere Rohregister und detaillierte Fehlermasken, zeitgewichtete Funk-Snapshots; Zigbee/Z2M und OTA-Hardwareabnahme, BatteryFlex Phase 6.
