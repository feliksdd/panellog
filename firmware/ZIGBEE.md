# PanelLog 0.2.x – Zigbee / OTA Inbetriebnahme
Laborstand, keine PV-Anlagenfreigabe. Die Kalibrierung, Messketten und lokalen Interlocks aus v0.1 bleiben erhalten. Auf dem ESP läuft kein MQTT/WLAN.

## Migration von 0.1.0 (Workstation)
Vorab bei angeschlossener UART und laufender Firmware:
```bash
python tools/panellog_uart.py /dev/ttyUSB0 get_cal > PL01_cal.json
python tools/panellog_uart.py /dev/ttyUSB0 get_model > PL01_model.json
python tools/panellog_uart.py /dev/ttyUSB0 status > PL01_status.json
```
Anschließend einmal **UART flash** (Bootloader, Partitionstabelle und App), nicht nur App-OTA. NVS und PHY bleiben bei 0x9000 / 0xf000. Nicht erase_flash ausführen. Erste App ist ota_0 bei 0x10000, ota_1 bei 0x1d0000, jeweils 1792 KiB. otadata 0x390000, Zigbee-Netzspeicher 0x392000; letztere Partitionen sind bei Migration frisch. Beim erneuten UART-Recovery nach OTA muss auch otadata zurückgesetzt werden, damit ota_0 bootet (nur diesen Bereich löschen). Kalibrierung bleibt unabhängig vom Netzwerk.
```bash
idf.py -p /dev/ttyUSB0 flash
# Anschließend BOOT_N HIGH und EN kurz LOW, ggf. DTR/RTS-Verbindungen trennen.
python tools/panellog_uart.py /dev/ttyUSB0 zigbee_status --debug
```
UART bleibt 115200 8N1. Das Skript setzt DTR/RTS inaktiv vor open, wartet 2 s, sendet CRLF und filtert Nicht-JSON. Falls der Adapter trotzdem beim open einen Reset verursacht, EN / BOOT_N nach Flashen abziehen. POA GPIOs einmalig initialisiert; Fehlerübergänge statt periodischen GPIO-Init-Logs, Backoff 1–60 s. Optional POA per get_cal/set_cal (revision erhöht, poa_enabled=false) deaktivieren.

## Zigbee2MQTT 2.x auf dem Pi
- Datei `zigbee2mqtt/panellog.mjs` in den Ordner `data/external_converters/` der Z2M-Instanz kopieren. Z2M neu starten; externe JS-Konverter müssen in der Installation erlaubt sein. Bei HA Discovery `homeassistant.enabled: true`, MQTT-Integration in HA; `availability.enabled: true`.
- Permit join in Z2M öffnen, PL mit stabilem Labornetzteil starten. Factory-new sucht 180 s lang (Backoff 1–32 s). Keine Boot-Taste nötig. Nach erfolgreichem Join Permit join schließen.
- UART `zigbee_status`: ready, joined, factory_new, channel, short_address, pair_remaining_s, ota_active.
- `zigbee_pair`: neues zeitlich begrenztes Fenster nur factory-new, nicht bei bestehender Netzidentität.
- `zigbee_rejoin`: Neustart mit Netzwerkpersistenz, keine Löschung. ZB-Stack übernimmt Wiederbeitritt. `zigbee_reset`: ausschließlich Zigbee-Factory-Reset, Neustart; Kalibrierung und Zähler unverändert außer möglichem noch nicht gespeichertem Delta. Beide nur nicht-ARMED und ON.
- Receiver-on-when-idle End Device, kein Router. Nachtabschaltung darf kein Mesh-Routing unterbrechen. Rejoin/Funkverlust bleiben ohne Schalthandlung.
- Gerät sollte als PanelLog erkannt werden. Name z.B. PL01. Ein vollständiger Snapshot ca. alle 15 s, MQTT `zigbee2mqtt/PL01`. Null = ungültig. `zigbee_frame_seq` nur bei vollständigem Frame. Mit `boot_id`, `window_seq`, `sample_end_ms` auf Alter und Duplikate prüfen; retained / linkquality / Teilframes nicht als neue Messung für BatteryFlex verwenden.
- `zigbee2mqtt/PL01/get` Payload `{"voltage":""}` fordert neuen vollständigen Snapshot an; `{"calibration_config":""}` bzw. `{"model_config":""}` liest vollständigen Parametersatz.
- `/set` Calibration/Model: vollständiges JSON (Objekt oder JSON-String), revision erhöhen; lokaler UART ARM (600 s) erforderlich, Gerät ON; nach Änderung disarm. Auf MQTT-Rückmeldung und UART-Readback prüfen. Keine Teilwrites, keine Änderung bei ungültiger Revision. Max. 2048 Byte, CRC32.
- ON ist passiv freigegeben, OFF nur mit vorhandener lokaler UART ARM-Freigabe, unveränderten Interlocks und Lease; `{"state":"OFF"}` = 120 s, `{"off_lease_s":60}` = 60 s; `{"state":"ON"}` bzw. `{"disarm":"DISARM"}` = Freigabe. Kein Toggle und keine Remote-ARM-Funktion. Kein optimistischer MQTT-State, ausschließlich physikalische Rückmeldung (shutdown_feedback). Test nur im Labor ohne PV-System.
- Energiezähler nicht als HA total_increasing ausgeben, bis high-water Projektion über Checkpoint-Rücksprünge in BatteryFlex/HA umgesetzt ist. HA-Discovery wird von Z2M erzeugt, nicht durch ESP oder zusätzlichen MQTT-Publisher.

## Protokoll v1
Endpoint 1 HA, Basic + Identify Server, projektspezifischer Cluster 0xFC10 ohne Manufacturer-Specific-Bit, OTA Client 0x0019. Kein standardmäßiger OnOff-Cluster außerhalb des Leases (Switch über projektspezifische Transaktion), keine irreführenden Standardcluster-Spiegel.
ZCL Octet String mit genau 56 Nutzbytes (ZCL Längenbyte separat); Attribute 0 snapshot report, 1 request write, 2 response report. Snapshot Header: u8 schema=1, u8 type=0, u8 index, u8 count, LE u32 boot, LE u32 report_seq, fünf LE IEEE754 binary64, vier Paddingbytes. Feldreihenfolge `main/wire_fields.h`; Bool 0/1, NaN wire-intern → MQTT null; state 0 OFF/1 ON, feedback 0 unknown/1 on/2 off/3 transition/4 mismatch. Firmwareversion als OTA u32. Physikalische Einheiten analog UART. Counter intern uint64, Export doubles in kWh/Ah analog UART (nicht Roh-µWh); Feldliste umfasst Analog-/INA-/POA-Rohdaten. Ein RAM-Snapshot, kein zeitgewichtetes Lernfenster. Fragmentsammlung max. 10 s; veraltete/partielle Frames verworfen. Snapshots 15 s, zusätzlich /get; Linkbudget/Framegröße an realem Netzwerk prüfen.
Request/response: u8 schema=1, u8 op (1 get_cal, 2 get_model, 3 set_cal, 4 set_model, 5 actuator, 6 snapshot), u8 index/count, LE u32 transaction, LE u32 CRC32, LE u16 Gesamtlänge, 2 Padding, 40 Nutzbytes. Request strikt sequentiell, 10 s Timeout, response fragments assemblieren und CRC prüfen, Fehler via JSON result. Commit nur nach vollem Datensatz. MQTT ACL und lokales Servicefenster; Zigbee Netzschlüssel sind kein individueller App-Authentisierungsschlüssel. Test-Herstellerkennung 0xFFF1 nur privates Labor, keine CSA-Zuteilung beansprucht.

## OTA
Z2M-OTA Client, zwei Slots, Bootloader-Rollback. Vorher **stabile, strombegrenzte externe Laborversorgung**, Gerät ON und disarmed; 30 s gültige Rail/PGOOD/INA, VDC >=18 V. Kein OTA am realen PV-System. Während Download kein ARM/OFF und keine Funk-Snapshots. ESP-IDF validiert App-Image; Projektname und Version müssen zum OTA-Header passen. Nur höhere Version zugelassen. Erst vollständiger Download + Checkpoint, dann Bootslot wechseln; nach Neustart fünf Sekunden lokale Mess-/NVS-Prüfung vor Validierung, sonst Rollback. Kein Secure Boot und keine kryptographische Signatur des Images: nur vertrauenswürdige lokale OTA-Dateien verwenden.
```bash
# Workstation: ab v0.2.0 eine echt höhere Version für OTA bauen
idf.py -B build_ota -D PL_FW_VERSION=0.2.1 build
python tools/make_ota.py build_ota/panellog.bin ota
```
Kopiere `PanelLog-0.2.1.zigbee` und `panellog-ota-index.json` in den Z2M-Datenordner; bestehende Indexdatei nicht überschreiben, falls andere Geräte eingerichtet sind (Einträge zusammenführen). Z2M-Konfiguration:
```yaml
ota:
  zigbee_ota_override_index_location: panellog-ota-index.json
  disable_automatic_update_check: true
  default_maximum_data_size: 48
```
Z2M neu starten; OTA-Tab, Check for updates, Update. Nur höhere Dateiversion, 48 Byte Blocks; bei 250 ms Blockdelay kann das Update >1 h dauern. Nicht unterbrechen, außer bei geplantem Power-cut-Test. Nach OTA UART status und get_cal/get_model gegen Vorher prüfen, Bootslot und Version im Log prüfen. Bei Abbruch vor FINISH bleibt alte App; absichtlicher Ausfall nach Slotwechsel muss Rollback ergeben. Ein OTA-Image der selben Version ist kein Testupdate. 
Offen bis HW-Abnahme: Pairing/Interview, 24h Rejoin, Funkbudget, tatsächliche HA-Discovery, Konfig-/Aktor-Transaktionen, OTA-Abbruch/Rollback, NVS-Recovery und Brownout. BatteryFlex produktive Phase 6 nicht Teil dieses Releases.
