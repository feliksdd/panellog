# Labor-Inbetriebnahme – PanelLog v0.1.0

Kein elektrischer Freigabenachweis; nicht am PV-System beginnen. Testaufbau vom MPPT und Modul getrennt, regelbare strombegrenzte DC-Quelle. Q1 ist keine sichere Trennung, nach Reset passiv ON. Isolierte Messtechnik bei Einbau; keine geerdeten Adapter, die den Strompfad brücken können.

## Checkliste

| Schritt | Prüfung / Soll |
|---|---|
| 1 | Bestückung/Polarität/DNP, J6/J7 Versorgung, Kurzschluss und RSH1 Kelvin-Anschlüsse vor Spannung prüfen |
| 2 | Strombegrenzung, nominal 3.3V Rail, PGOOD und Startverhalten messen; erst dann UART verbinden (3.3V, nicht einspeisen) |
| 3 | Flash/Boot: Log mit boot_id, reset_reason; state ON, armed false; GPIO18 LOW. Prüfe das auch auf Scope während Boot/Reset. |
| 4 | status/raw: INA 0x40, plausible Busspannung, signed Stromnullpunkt, PCB/INA-Temperatur, ADC rail ~1.65V, Pt1000 nahe 0.21–0.23V |
| 5 | Pt1000 mit Präzisionswiderständen abgleichen: 1000Ω bei 0°C, 1097.35Ω bei 25°C; offen/kurz muss null ergeben. Rail/Drain/ADC gegen DMM. |
| 6 | Optional POA anschließen nur spannungsfrei. GPIO22/23, korrekte Paarung; dark offset, NTC plausibel, AIN3 ~1.65V. Bedecken/beleuchten, Vergleichsreferenz verwenden. Bei NACK laufen INA/Aktorik weiter. |
| 7 | Bei strombegrenzter ohmscher Testlast und VDC >=18V (kein realer MPPT), 30s nach ON, explizit arm, off 30. Prüfe Gate, Drain und Strom mit unabhängigen Messmitteln. OFF-Plausibilität nicht als Trennnachweis ansehen. |
| 8 | status: state OFF, nach 0.5s stabiler Evidenz off_plausible; mit wiederholtem OFF Lease verlängern, kein weiterer Gateimpuls. on/disarm oder Lease-Ablauf: GPIO18 LOW. |
| 9 | Kalibrierdatensatz auslesen, anhand Referenzmessungen anpassen, Revision erhöhen; invalid/alte Revision ablehnen, gültige bleibt nach Reset. Prüfe Messungen und Zähler nach Reset. |
| 10 | Zähler mit berechenbarer DC-Last, Gap und künstlichem Spannungsausfall prüfen. Dokumentiere Verlust/epoch/Resetgrund; nichts in BatteryFlex integrieren. |
| 11 | Erst nach unabhängiger Messung von VGS/VDS, SOA und Transienten mit realer Modul-/MPPT-Kombination weitere Schaltversuche. |

Fehlerfall: bei unplausiblen Rohdaten oder Schaltstatus keine höhere Leistung anlegen. Firmware-Faultmeldungen ersetzen keine Hardwarediagnose. Messungen und Bedingungen für jeden Knoten archivieren.

ADC-Reihenfolge raw: rail/drain/PT/PCB. POA-Counts n01 diff Shunt, n2 NTC, n3 lokale Rail/2. Nominal 7501 Counts bei 1000W/m² und 25°C, keine Kalibrierfreigabe. Referenz-NTC und PCB-NTC vorläufig Beta; tatsächliche Temperaturabweichung dokumentieren.
