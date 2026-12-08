# PanelLog – Firmware- und Integrationsspezifikation

Revision 1.0 – 2026-12-08. Normative Entwicklungsanforderungen, keine Hardware- oder Sicherheitsfreigabe. MUST = Abnahme erforderlich; SHOULD = begründete Abweichung zulässig. Zahlen als Startparameter bzw. Entwicklungsziele, sofern nicht als Schaltungswert gekennzeichnet.

## 1. Ziel, Quellen und Grenzen

Ein PV-versorgter ESP32-C6-Knoten je Modul/MPPT: kalibrierte Messung, lokale Energieintegration, optionaler POA, parametrisches DC-Modell, diskreter Modulschalter, Zigbee2MQTT und HA-Discovery. BatteryFlex übernimmt Training, Prognose, Anlagenbilanz und übergeordnete Entscheidungen. Keine Cloud, kein WLAN/MQTT auf dem ESP, keine PWM und keine sicherheitsgerichtete Freischaltung.

Geprüfte aktuelle Repository-Dateien (Blob-SHA zur Reproduzierbarkeit, keine Commit-SHA):
- PanelLog [Schaltplan](../hardware/kicad/panellog.kicad_sch) 3ca7d3340b33f71105f5e70263dfcfbd9fabfae1; [Schaltung](schaltung.md), [Auslegung](auslegung.md), [Anwendung](anwendung.md), [POA-Schnittstelle](poa_schnittstelle.md), [Firmware](../firmware/README.md), bestehender POA-Treiber a6245c8f4e239fe6390e8420c3c16af7d7dfb3dc.
- POA [Schaltplan](https://github.com/feliksdd/poa-sensor/blob/main/hardware/poa-sensor.kicad_sch) c9cd2e75e71a25e070f058c1195fc20e130b4ec4; [Schaltung](https://github.com/feliksdd/poa-sensor/blob/main/docs/schaltung.md) 01f00f67a7a38f0cca77791f37ad2d748529fa4b.
- BatteryFlex [config.example.yaml](https://github.com/feliksdd/batteryflex-controller/blob/main/config.example.yaml) 7678f9168b038ebf2f19a36278859659530e6fa9; src/batteryflex/pv/telemetry.py 40785e967edec5e2eccbe7c3173732dfcc5aa744; forecast/manager.py 0d2e134078ce8e1b44100421dc12e76369685222; devices/zigbee2mqtt.py db0113d902daf04de5ea21d095d4a86f60876961; control/assets.py a00021559f273a0e8caaa20618c516d1d5609b86; control/energy_guard.py f1d0a66b7a0baa641623ef3ad74d94e47928bf67. Referenzdateien auf main, produktive Pi-Konfiguration nicht geprüft.

## 2. Hardwarevertrag (HW-01)

| Funktion | GPIO / WROOM-Pad | Schaltung |
|---|---|---|
| 3V3-Monitor | 0 / 8 | R20/R24 100k/100k, C19 100n |
| OFF-Feedback | 1 / 9 | R28 1M/R29 27.4k, C25 100n; R27 1M von VDC zum Drain |
| Pt1000 | 4 / 4 | R18 14.7k 0.1%, R19 1k/C18 100n, J3 |
| PCB-NTC | 5 / 5 | R21 10k, RT2 NTCG163JF103FT1S, R22 1k/C20 100n |
| INA SDA/SCL | 6/7 / 6/7 | 10k Pull-ups, 0x40 |
| INA ALERT | 10 / 11 | R16 Pull-up |
| SWITCH_OFF | 18 / 16 | HIGH = Q2 leitet, Q1 sperrt; LOW/Hi-Z = passiv ON |
| PGOOD | 19 / 17 | R7 47k Pull-up |
| POA SDA/SCL | 22/23 / 20/21 | separater Bus, J8, 2.2k Pull-ups |
| UART RX/TX | 17/16 / 24/25 | J4, 3.3 V |
| Boot | 8/9 / 10/15 | GPIO8 HIGH, GPIO9 LOW für Download |

MUST zentrale board-Konfiguration, keine duplizierten GPIO-Defines. Bestehender poa_soft_i2c benutzt fälschlich 21/22: vor Erstbetrieb auf 22/23 korrigieren. J4: 1=3V3-Referenz, 2=TX, 3=RX, 4=EN, 5=GND, 6=BOOT_N. Kein USB-Anschluss. Nicht ungeprüft extern speisen; galvanisch getrennte Mess-/Programmiergeräte im eingebauten Zustand.

LM5163 erzeugt nominal 3.288 V; UVLO typisch 9 V ein/8.4 V aus. Keine Nachtversorgung, kein garantiertes Brownout-Speicherfenster. PGOOD ist 3V3-Qualitätsindikator, keine Vorwarnung mit garantierter Restenergie. Bei Dunkelheit/Schwachlicht kann der Knoten offline sein oder mehrfach starten. Q1 ist bei Reset und Verlust der MCU-Versorgung hardwarebedingt passiv freigegeben, soweit VDC den Gatepfad versorgen kann. Keine persistente OFF-Wiederherstellung. D1, R23/C23 DNP; Transienten/SOA/Temperatur real prüfen. 60 V Entwurfsbereich, 15 A Auslegung, 20 A nur thermischer Betrachtungsfall. Plus durchverbunden; Bodydiode und Diagnosepfad bleiben. Kein Verbinden von MPPT-Massen.

J8: 1=3V3, 2=GND, 3=SDA, 4=GND, 5=SCL, 6=GND; maximal ein POA, 3 m Auslegungsziel. DIRECT Standard: R32/R33/R36 0R, P82B715 DNP; optional gepuffert nur beidseitig kompatibel. Kein abgesicherter Kabelabzweig; Kurzschluss kann gesamten Knoten resetten. Bei fehlendem POA darf lokale INA/Temperatur/Aktorik nicht blockieren.

## 3. Messwerterfassung (MEAS)

### 3.1 INA237
I2C 0x40; zunächst 100 kHz, Timing messen. ID/Reset-Konfiguration prüfen, ADCRANGE=1 (±40.96 mV), VSHUNT 0x04 signed16 ×1.25 µV, VBUS 0x05 ×3.125 mV, DIETEMP 0x06 signed12 linksbündig ×0.125 K. Diagnose zusätzlich CURRENT, POWER, CONFIG, ADC_CONFIG, SHUNT_CAL, DIAG_ALRT und ID; Statusbits genau nach Datenblatt. Rohregister nicht als kalibrierte Werte interpretieren. Konversionszeit z.B. je 1.052 ms und 16-fache Mittelung für V/I/T (~50.5 ms Zyklus); conversion-ready und vollständige gemeinsame Messung überwachen, keine Doppelzählung alter Register. Ziel 10 Hz, INA-Timeout begrenzt, Recovery ohne Aktor-Blockade.
- U = gain_v × raw_vbus × 0.003125 + offset_v.
- I = gain_i × (raw_shunt × 1.25e-6 − offset_shunt_v(T)) / R_eff(T).
- R_eff = R25 × (1 + alpha_R × (T_est − 25)); R25 nominal 0.001 Ω, alpha_R nur nach Charakterisierung (±50 ppm/K Toleranz ist kein gemessener Koeffizient). INA-Die/PCB-NTC sind keine direkte Shunt-Temperatur. Optionaler gemessener Offsetdriftterm. Nicht zweimal Gain über R_eff und gain_i kalibrieren.
- P = U × I; positiv Modul → MPPT. Negative Werte erhalten, nicht still auf 0 begrenzen. P ist Modulspannung × MPPT-Zweigstrom; ESP/POA-Eigenverbrauch außerhalb Shunt, Leitverluste in P enthalten. Keine direkte MPPT-Eingangsspannung; optional geschätzt U_mppt=U−Vdrain−I×R_eff (nur bei gültigen synchronen Messungen). Diese Größe nicht als exakte AC-Leistung ausgeben.
- Initiale Worst-case-Abschätzung ±(1.3% + 50 mA) vor Kalibrierung. Nullpunkt bei nachweislich I=0, Gain mit unabhängiger Stromreferenz 8–12 A, Spannung an zwei Punkten. Ziel nach Kalibrierung ~1% Strom ab 1 A; keine Freigabe vor Messnachweis.

### 3.2 ESP-ADC
ADC-Kanal/GPIO-Zuordnung über SDK ermitteln, kalibrierte Spannung via ESP-IDF ADC calibration; kanalbezogene Attenuation so wählen, dass normaler und Fehlerbereich darstellbar sind. Pt1000-Nutzsignal bei 0 °C ~0.210 V, bei 25 °C ~0.229 V. Versorgungshalbierung ~1.644 V; Drain bis ~1.6 V bei 60 V. ADC-Sättigung, nichtlineare Randbereiche, hochohmige Quellen und Sample/hold-Loading berücksichtigen; Mittelung/Median von Einzelwerten, kanalbezogene Zweipunktkorrektur. Nach Boot/Railänderung >=30 ms warten. Referenzmessung zeitnah zu Temperaturwerten.
- Vrail=2×Vadc0 (kalibrierbares Teilerverhältnis).
- Rpt=R18×Vadc4/(Vrail−Vadc4)−R_lead; R_lead umfasst beide Leitungen. Pt1000 IEC60751: R=1000×(1+A*T+B*T²+C*(T−100)*T³), A=3.9083e−3/K, B=−5.775e−7/K², C=−4.183e−12/K⁴ nur für T<0 °C, sonst C=0. Invertieren analytisch positiv, monoton per Bisektion negativ; Bereich −50…120 °C als Softwarestartwert, thermische Hardwaregrenzen separat. Pt1000 misst Rückseitenglas, nicht Zelltemperatur; keine fixe unvalidierte Umrechnung.
- Rpcb=R21×Vadc5/(Vrail−Vadc5). Konkrete TDK-R/T-Tabelle für RT2 interpolieren (log R), keine globale Beta-Näherung in Release. R21 1% und Leitung/thermische Kopplung berücksichtigen. NTC nahe Q1, keine direkte Junction-Messung.
- Vdrain=Vadc1×(1M+27.4k)/27.4k ≈37.496×Vadc1. Q1 offen/unbelastet: Vdrain≈0.5068×VDC; ADC≈0.013515×VDC. ADC RC ~2.7 ms. PGOOD getrennt als GPIO.
- Nenner <=0, ADC-Rail/Überlauf, Sensor außerhalb R/T-Gültigkeit oder PGOOD low => betroffene Größe ungültig. Diagnose open/short/range soweit unterscheidbar, niemals 0 °C als Fehlerwert. 1 Hz Temperatur/Rail; Drain 20 Hz bei Übergängen, sonst 10 Hz; Rail/PGOOD bei Ereignis.

### 3.3 POA Rev 0.3
Keine MCU auf Sensor. ADS1115 0x48, ALERT/RDY nicht verdrahtet. GPIO Open-Drain ohne interne Pull-ups, 25 kHz Startwert; begrenztes Clock-Stretch/NACK/Retry, 9 Takte Recovery nur wenn SCL losgelassen. Eigener Task, kein Busy-Wait über lange Konversion; backoff 1…60 s. Vor Sensorvalidierung >=100 ms nach Versorgung. AIN0−AIN1 differenziell ±0.256 V (7.8125 µV/count), 1 Ω Shunt 0.1% 25 ppm/K; positive Referenzzellenstromrichtung. AIN2 NTC1 NTCG103JF103FT1, AIN3 lokale Analogversorgung geteilt durch R2/R3 47k/47k; beide single-ended ±4.096 V, 125 µV/count. R12 10 Ω trennt Analogversorgung; Vlocal nicht mit PanelLog-Vrail gleichsetzen. Jede MUX/PGA-Änderung vollständige frische single-shot Konversion abwarten. Tatsächlichen SPS/AVG so wählen, dass 1–5 Hz komplette POA-Sätze möglich sind; bestehender 8fach-Mittelwert plus zwei Temperaturkanäle und Busy-Wait ist zu benchmarken, kein 10-Hz-Versprechen. Temperatur/Rail dürfen mit 1 Hz separat aktualisiert werden, Zeitstempel separat.
- Vsh_ref=n×7.8125e−6, Iref=(Vsh_ref−Vdark)/Rsh_ref.
- Vlocal=2×n3×125e−6, Rntc=47000×(n2×125e−6)/(Vlocal−n2×125e−6); Teilerfaktoren kalibrierbar.
- Zelltemperatur per TDK-R/T-Tabelle NTC1, NICHT RT2-Tabelle. ADC-Loading (23.5k Quellimpedanz AIN3), Temperaturdrift und Toleranzen charakterisieren. Bei 25 °C ~0.579 V/10k; lokaler Rail ~3.3 V.
- G=(n−n0)/(S25×(1+alpha×(Tref−25))). Nominal S25=7.5008 counts/(W/m²) bei Rsh=1Ω, Iref_STC=58.6mA, alpha=26.5µA/K /58.6mA=0.000452/K. Aktueller Treiber alpha=0 und Beta=3380 sind Prototypdefaults, ersetzen. Dunkeloffset und montierten Sensor inkl. Deckel in gleicher Ebene mit Referenzzelle kalibrieren; nominale Werte als provisional, nicht calibrated. Keine doppelte Anwendung von Shunt/Gain und Counts-Kalibrierung. Kleine negative G-Rohwerte diagnostisch erhalten, physikalische G=max(0,Graw) nur bei gültigem Sample. Überlauf/NTC-Fehler als ungültig. Keine separate Leerlaufspannung messbar; reference_voltage ist Shuntspannung, nicht Voc.
- POA misst lokale silikongewichtete effektive Einstrahlung mit Fenster-/Winkel-/Spektralfehler, keine meteorologische Globalstrahlung. Unverschattete Referenzposition dokumentieren; lokale Verschattung des Moduls kann räumlich abweichen. Kein Sensor = unavailable, nicht 0. Plausibilitätsbereich zunächst 0…1600 W/m² (außerhalb flag, Rohwert erhalten); Kalibrierunsicherheit und Winkeltests separat.

## 4. Lokales Modell (MOD-01)
ESP berechnet reproduzierbar aus gemessener G und Rückseitentemperatur; BatteryFlex trainiert und provisioniert. Keine Wetterprognose, geo-/Sonnenstand, lernende Parameter oder Anlagenstrategie auf dem ESP. Model v1:
g=G/1000; fT=1+gamma_p_per_k×(Tmodule+delta_cell_k−25); fLL=1+k_ll×(1−g) für 0<=g<1, sonst 1; P_expected=max(0,Pstc×g×fT×fLL×module_gain).
Solarwatt 400 Wp Startwerte aus BatteryFlex-Profil (Nameplate prüfen): Pstc=400 W, gamma=−0.0033/K, k_ll=(78.5/80−1)/0.8=−0.0234375; gain=1; delta_cell_k=0 (provisorisch). Alternative 405 Wp separat parametrieren. Kein AC-Clipping auf DC-Modell. Bei gültigen Messwerten P_25=P/fT; ratio=P/P_expected nur bei P_expected>=20 W und freigegebenem Modul, Abweichung=P−P_expected; ratio als dimensionsloser Modellquotient (nicht normgerechte PR). Modellgültigkeit hängt von G, Temperatur, Parameterrevision und Zeitkohärenz ab; Erwartungsleistung auch bei OFF möglich, Ist-/Modellquotient bei OFF ungültig. Kein Glätten über Schaltgrenzen. Modell ist nicht Beobachtung, darf nicht als gemessene Leistung zurück ins Training fließen.
Testvektoren: 1000 W/m²,25°C =>400W; 200,25=>78.5W; 800,45=>297.48W (400×.8×.934×.9953125 = 297.479); 0=>0W; fehlende POA => null. C/Python gleiche Referenzvektoren, Toleranz 0.01 W. fT und Nenner positiv, finite, parametrierte Grenzen, kein Extrapolieren außerhalb validierter Temperatur/Einstrahlung. Bei unbekanntem Montageoffset Modell als provisional kennzeichnen. IAM/Albedo/Horizon-Shading und Wechselrichterwirkungsgrad zentral, bei gemessener POA keine doppelte Transposition/Abschattung.

## 5. Zeitbasis, Energie und Persistenz (COUNT)
Monotone esp_timer-Zeit in µs, 64-bit Ganzzahlzähler µWh/µAh und µWh/m² mit Fraction-Rest; trapezförmige Integration tatsächlicher P/I/G Samples, positive/negative Anteile separat bei Nulldurchgang aufteilen (lineare Interpolation). Energie in kWh, Ladung Ah, Einstrahlung kWh/m² publizieren. Integrate actual forward/reverse, charge forward/reverse, expected und estimated curtailed energy (nur bestätigtes OFF und gültiges Modell; max(P_expected−P,0)), irradiation. Messlücken nicht überbrücken (>0.5 s INA, >3 s POA als Startwert), keine Integration während Boot/ungültiger Versorgung, Zähler je Kanal unabhängige valid_seconds/gap_seconds. Kein rückwirkendes Integrationsupdate bei Parameterwechsel; Intervall an Revisionen auftrennen. Beispiel 400 W 10 s=1.111111 Wh; 10 A 360 s=1 Ah; 1000 W/m² 3600 s=1 kWh/m².
NVS Journal A/B mit schema, counter_epoch, sequence, CRC, atomarem Snapshot/Readback; niemals still auf 0 bei beschädigter Persistenz. Speicherung anfangs nach 5 min **oder** 10 Wh seit letzter Speicherung, Mindestabstand 30 s, nur bei Änderung, nach Messung Flash-Verschleiß bewerten. 400 W: 10 Wh=90 s, 300 W 120 s; ohne zusätzliche Hold-up-Lösung verbleibt möglicher Verlust bis zum nächsten erfolgreich persistierten Snapshot. 5 min bei 400 W=33.3 Wh konservative zeitbasierte Obergrenze bei intakter Speicherung und ohne Schreibverzug; der 10-Wh-Trigger reduziert sie im Normalbetrieb. PGOOD-Event nur best effort sichern; nicht im ISR. Test realen Energieverlust bei wiederholtem UVLO, Schutz gegen Reset-Schleifen und NVS-Schreibfehler. Kein Flashwrite pro Sample. Expliziter Service-Reset erzeugt neue epoch; Neustart neue boot_id. Pi erkennt Rücksprung gleicher epoch als checkpoint rollback, nicht als neue Gesamterzeugung; keine künstliche Differenz addieren, HA total_increasing nur für monotone Exportprojektion (hold high-water bis aufgeholt, Verlust kennzeichnen). Keine Tageszähler auf ESP, keine RTC vorausgesetzt. Batterie-/PV-DC-/AC-Zähler strikt getrennt.

## 6. Aktor (ACT)
state ON = PV freigegeben (SWITCH_OFF LOW), OFF = Abschaltauftrag (HIGH). Kein Toggle, PWM oder unbeschränkt persistentes OFF. Boot GPIO18 auf LOW latch vor Output-Enable; Startzustand ON-requested, physical unknown; Reset/Watchdog/PGOOD low und OFF-lease expiry geben Q1 frei. Hardware Fail-ON im Sinne Ertragsfreigabe, NICHT Schutzabschaltung. Kommunikation weg: gültigen OFF-Auftrag nur bis Frist halten, dann ON. Vorschlag lease 120 s, Renew alle 30 s (konfigurierbar 30…600 s, vor Einsatz BatteryFlex Guard-Ausfallanalyse). Keine retained set, keine alte nach Reconnect gepufferte Schaltung. Wiederholtes OFF erneuert Lease ohne Impuls; ON beendet Lease, keine Flash-Schreibvorgänge. Mindestverweilzeit 30 s als normale Strategie, explizite OFF-Schutzanforderung nicht dadurch verzögern; NOT safety rated. 90 s MPPT-Settling nach Freigabe im Pi, lokal transition-marking.

Zustandsmaschine: BOOT → REQUESTED_ON/VERIFY_ON → ON_PLAUSIBLE oder UNKNOWN; OFF-Auftrag → VERIFY_OFF → OFF_PLAUSIBLE / UNKNOWN / MISMATCH; expiry/ON → VERIFY_ON. Keine Endlosschleifen, keine automatische Toggle-Recovery. Rückmeldung basiert auf realer Drain-/Strommessung, nicht GPIO/ACK.
- Bei PGOOD und frischem VDC>=18 V, nach >=100 ms OFF: Vdrain>=0.35×VDC und |I|<=0.15 A durchgehend 500 ms => OFF_PLAUSIBLE. Messzeitfenster max 3 s als Startwert; keine Freigabe ohne realen MPPT-Test. Last kann Drain herunterziehen, Bodydiode kann leiten; deshalb niedriger Drain allein kein Defektnachweis.
- ON: niedrige Drainspannung plausibilisiert leitenden Pfad (Startwert Vdrain<=max(0.2 V,0.02×VDC)); positiver I stützt, keine Stromforderung bei MPPT-Idle. VDC/PGOOD/Alter ungültig => UNKNOWN; stabile widersprüchliche Evidenz => MISMATCH, Fault-Latch diagnostic bis quittiert/neuer verifizierter Auftrag. Unbekannt nicht als OFF bestätigt. Dedicated task max 50 ms Reaktionslatenz unabhängig von I2C/RF/NVS. Schaltvorgänge in Ereignislog mit command_id, Ziel, tatsächlichem Status, lease_remaining_s und Fehler.
- In HA state ist Sollzustand, shutdown_feedback (on_plausible/off_plausible/unknown/mismatch) separat. BatteryFlex darf state nicht als physisches ACK interpretieren. Schutz des BMS bleibt unabhängig; bei Verlust der PanelLogs muss bestehender Guard/Wechselrichterpfad weiterwirken. Test Transienten am realen MPPT mit isolierter Messtechnik; kein Betrieb bei unerfüllter SOA.

## 7. Zigbee/Z2M/HA (COM)
ESP-IDF und ESP Zigbee SDK kompatibel pinnen (Versionsauswahl beim Build gegen offizielle Doku); C/C++, FreeRTOS, Zigbee End Device receiver-on-when-idle statt Router: PV-Nachtabschaltung soll keine Routing-Infrastruktur zerstören; dauerhaft versorgte Router extern. Pairing über zeitlich begrenztes Servicefenster (UART/Factory reset); keine ungesicherte automatische offene Join-Freigabe. Netzwerkdaten persistent, automatisches Rejoin mit backoff; Rejoin darf keine OFF-Aktion auslösen. Factory reset Netzwerk getrennt von Kalibrierung/Zählern. 4MB Flash: Partitionstabelle, zwei OTA-Slots, NVS/Zigbee-Storage vermessen; OTA nur bei stabiler Versorgung, validiertes Image/rollback, lokale UART-Recovery. Keine OTA-Freigabe ohne Power-cut-Test. Zigbee API nur aus zuständigem Kontext/Lock.
- Endpoint 1 Basic 0x0000, Identify 0x0003, OnOff 0x0006 (state ON=freigegeben; Toggle ablehnen); Endpoint 1 Electrical Measurement 0x0B04 und Metering 0x0702 nur wenn Semantik/Skalierung DC-konform im SDK verifiziert; authoritative Messsnapshot über Herstellercluster. Endpoint 2/3/4 optionale Temperature Measurement 0x0402 (module/pcb/ref), OTA client 0x0019. Keine Lux-Missbrauchsabbildung für W/m².
- Herstellercluster Entwurf 0xFC10 (kein beanspruchter Hersteller-Code; gültigen Code/Frame-Typ vor Implementierung festlegen). Versionierte binäre Snapshot-Kommandos statt lose Attribute für atomare Messfenster. Kleine Frames (Ziel <=60 Nutzbytes, mit realem APS-Security-Overhead messen), logisch getrennt electrical, thermal/POA, model/counters und diagnostics; gemeinsame boot_id/window_seq/monotonic end und Validmask. Converter setzt konsistente Gruppen zusammen, keine alter/neu vermischten Lernframes. Zigbee Scaling: signed int32 mV/mA/mW, int16 centi°C, uint32 deci W/m², uint64 µWh als zwei uint32 oder explizit geprüftes Zigbee-UINT64; JS-BigInt intern und sichere gerundete Zahlen für HA. Sentinel nur wire-intern und dokumentiert; MQTT null bei invalid, kein NaN/infinity. IDs/Attribute und Encoding in versioniertem schema/Golden Frames vor C/JS-Implementierung fixieren. Standardcluster-Spiegel und custom dürfen keine widersprüchlichen MQTT-Werte erzeugen.
- Z2M external converter mit modelID PanelLog, manufacturerName projektdefiniert; fromZigbee/toZigbee, exposes, configure/reporting, get, availability und HA discovery testen. Kein eigener MQTT-Client ESP. Standardtopic zigbee2mqtt/<friendly_name>; /get read-only gezielte frische Messanforderung, /set state/config; nicht den letzten Cache als neue Erfassung reporten. Bridge-Resubscribe/Coordinator-Neustart testen. Diagnose-Service UART als Fallback. HA device_class voltage/current/power/energy/temperature, state_class measurement bzw. total_increasing nur für monotone Zähler, irradiation als kWh/m² ohne falsche energy device class. Optionale Sensoren unavailable. Diagnoseentities standardmäßig deaktivierbar. Z2M Discovery alleiniger Besitzer PanelLog-HA-Entitäten.
- Normalreport 10 s synchrones Messfenster (U,I,P zeitgewichtete Mittelung von U×I, nicht Produkt der Mittelwerte; POA zeitlich ausgerichtet, T jeweils Alter), 60 s Zähler/Temperatur, 300 s Diagnostik; Schalt-/Fault-Events sofort. Min 2 s außer Schaltstatus; keine ungebegrenzten change reports. Vier Knoten × 6 Frames/10 s =~2.4 Frames/s vor ACK/Retry; messen bei schlechter RF. Bei Lernung auf Pi 10-s-Fenster, pro Fenster nur ein Sample. Offline nach z.B. 45 s ohne frischen Frame; nachts erwartet, nicht 0 eintragen. On-demand read liefert frischen group timestamp oder Fehler.

## 8. MQTT-Vertrag v1 (API)
Alle Messgrößen lesbar; minimale Standardoberfläche im Normalbetrieb, Detaildiagnose auf /get und UART. Read (R), command (W), Konfiguration R/W; MQTT Zahlen in SI-Einheiten, keine Stringzahlen. Ungültige Werte null explizit inkl. quality; keine retained command.

| Property | Typ / Einheit | Zugriff / Bedeutung |
|---|---|---|
| voltage,current,power | number V,A,W | R, DC gemessen signed I/P |
| energy,energy_reverse | number kWh | R, getrennte Vorwärts/Rückwärtszähler |
| charge,charge_reverse | number Ah | R |
| module_temperature,pcb_temperature,ina_temperature,reference_cell_temperature | number °C | R, Glas/PCB/Die/Zelle |
| pt1000_resistance,pcb_ntc_resistance,reference_ntc_resistance | number Ω | R |
| supply_voltage,poa_supply_voltage,drain_voltage | number V | R |
| shunt_voltage,reference_voltage | number mV | R |
| reference_current | number mA | R |
| irradiance,irradiance_raw | number W/m² | R, kompensiert/unkorrigierter physikalischer Rohwert |
| irradiation | number kWh/m² | R |
| power_expected,power_normalized_25c,power_deviation | number W | R |
| temperature_factor,performance_ratio | number | R, dimensionslos |
| energy_expected,energy_curtailed_estimated | number kWh | R, modelliert |
| state | ON/OFF | R/W, Soll PV-Freigabe |
| shutdown_feedback | enum on_plausible/off_plausible/unknown/mismatch | R |
| shutdown_fault,pgood,poa_present,measurement_valid,model_valid,calibrated | bool | R; measurement_valid bezieht sich nur auf U/I/P |
| lease_remaining_s,uptime_s,window_duration_s,poa_age_s,module_temperature_age_s | number s | R |
| boot_id,window_seq,counter_epoch,calibration_revision,model_revision,schema_version | number uint32 | R |
| sample_end_ms | number monotone ms seit Boot | R, uint64 intern |
| quality_flags,fault_flags | uint32 | R, unten |
| valid_seconds,gap_seconds | object je Zähler | R |
| reset_reason,firmware_version,hardware_revision,configuration_status | string | R |
| raw | object | R auf Anfrage: vier ADC counts+mV, INA register 0x00…ID nach Datenblatt, POA n0−1,n2,n3, PGA/SPS, I2C/CRC/recovery counts, letzte Fehler, RSSI/LQI sofern Stack verfügbar |
| calibration_config,model_config,reporting_config | object | R/W transaktional |
| command_id,last_command_id | uint32 | W/R, Echo des zuletzt angenommenen expliziten Auftrags |

quality_flags Bits: 0 electrical valid, 1 module temp valid, 2 PCB temp valid, 3 INA temp valid, 4 POA valid, 5 POA calibrated, 6 model valid, 7 switch feedback valid, 8 rail valid, 9 window coherent, 10 transition, 11 nominal calibration, 12 counter discontinuity. fault_flags: 0 INA I2C, 1 INA saturation, 2 ADC range, 3 PT open/short, 4 PCB NTC, 5 POA unavailable (nur konfiguriert), 6 POA invalid, 7 PGOOD low, 8 actuator mismatch, 9 storage invalid, 10 time gap, 11 config rejected, 12 watchdog reset; reservierte Bits null. Keine Fehlermeldung für absichtlich nicht installierten POA. Einzelqualität aus Flag+null, kein globales Alles-oder-nichts.

Beispiel kohärenter electrical/model Snapshot (Teilgruppen im Converter mit derselben window_seq zusammenführen):
```json
{"schema_version":1,"boot_id":2345,"window_seq":81,"sample_end_ms":810000,"window_duration_s":10,"voltage":32.84,"current":6.124,"power":201.11,"energy":12.456,"module_temperature":28.7,"irradiance":523.4,"state":"ON","shutdown_feedback":"on_plausible","measurement_valid":true,"model_valid":true,"calibration_revision":2,"model_revision":12,"counter_epoch":1}
```
BatteryFlex ordnet IEEE-Adresse dauerhaft dem Modul zu; Friendly Name frei änderbar, Mapping explizit in Config. snapshot muss im Converter als eigenes zusammenhängendes Objekt oder einzelnes Topic (z.B. /sample, falls Converter/Extension unterstützt) verfügbar sein; Z2M merged state allein unzureichend. Falls keine separate native Publikation: expose eines atomaren snapshot JSON-Strings mit seq; nur dessen neue Sequenz als Lernsample verarbeiten. HA flache Werte separat.

## 9. Kalibrierung/Parameter (CFG)
Separate NVS Datensätze calibration, model, reporting, counters. Jeder schema/revision/hash, factory defaults nominal, field calibration inklusive Datum/Referenz/Temperatur im Pi archivieren. Kalibrierungsparameter: INA offset_shunt_v, gain_i oder R25, gain_v/offset_v, optional alpha_R und Offsetdrift, ADC je Kanal gain/offset, rail/drain divider_ratio, R18/R21, Rlead, R/T curve revision/offset, POA n_dark/S25/alpha und Teiler/NTC, gültige Unsicherheiten. R25 start 0.001 Ω, S25 nominal 7.5008; Referenzzelle als provisional bis Feldabgleich. Kalibrierung nur expliziter Serviceauftrag, kein automatisches Wetter-/Ertragslernen.
Modellparameter: model_id='dc_linear_v1', p_stc_w 1…1000, gamma_p_per_k −0.01…0, module_gain 0.5…1.5, low_light_k −0.5…0.5, delta_cell_k −15…15, valid_min/max temp/G. Grenzen Startwerte, nicht Auslegungsfreigabe. Beispiel /set {"model_config":{"schema":1,"revision":12,"p_stc_w":400,"gamma_p_per_k":-0.0033,"module_gain":1,"low_light_k":-0.0234375,"delta_cell_k":0}}. Keine beliebigen Expression-Interpreter. Ganzes Objekt validieren, finite Zahlen, positive Nenner, Cross-Checks, unbekannte Felder ablehnen. Staging über begrenzte Zigbee-Fragmente (transaction_id, index/count, CRC32), Timeout 10 s, vollständiger commit, NVS verifiziert dann atomar ab nächstem Sample, Rückmeldung revision/hash+status; identische Revision/hash idempotent, abweichender Inhalt gleicher Revision ablehnen, rollback durch höhere Revision mit früherem Inhalt. Keine Flash-Schreibvorgänge bei unverändertem Inhalt. Kalibrierung nicht über HA normale Slider verstellbar; ACL/Servicefenster, keine Secrets in Repository.
Reporting-Intervall und lease konfigurierbar mit begrenzten Bereichen; sichere Hardwarepolitik nicht via beliebige Parameter abschaltbar. Pi verteilt nur nach Kandidatenvalidierung; ESP gibt jeden tatsächlich verwendeten Parametersatz auf Anfrage zurück.

## 10. BatteryFlex-Integration (BF)
Aktueller Code: PvTelemetryManager liefert derived.pv.<asset>.module_<index>.power_w sowie Plant sample_time/telemetry_age_s; Datenqualität GOOD bis 90s physisches Alter; PvTelemetryAssetView hält bei ECU-B unabhängigen Shelly als AC ground truth, EVT kann frische WR-Telemetrie nutzen. ForecastManager akzeptiert bereits ModuleSpec.power_signal, temperature_signal, poa_signal; _learn_module_models vergleicht MPPT-Summe mit zeitlich gematchtem AC (Toleranz max(35W,20%,2×Unsicherheit)), verwirft clipping bei >=94% WR-Nennleistung, fehlende/stale Werte und inkonsistente Zeiten. _learn_new_module_samples dedupliziert bisher pro Anlage nach Inverter-Zeit. Das ist für asynchrone echte DC-Modulsensoren nicht unverändert geeignet. Zigbee2MqttHub.status liest generische state/power/voltage/current/energy und setzt Empfangszeit bei jeder JSON-Nachricht; set_on wartet lediglich auf state, nicht auf physische Bestätigung. Retained/Teilreport kann so scheinbar frisch sein.

MUST separaten PanelLogTelemetryManager/Adapter in bestehender pv-Schicht ergänzen, keine Investition in zweiten Daemon oder zweiten MQTT-Broker; vorhandenen Hub um atomare snapshot/availability und echte Sample-Metadaten erweitern oder separaten Subscription-Pfad im selben Prozess. Keine Änderung der Semantik bestehender Shelly/ECU/EVT Signale oder C2-Powerbutton. Config (Vorschlag, noch nicht implementiert):
```yaml
panellog:
  enabled: true
  base_topic: zigbee2mqtt
  max_sample_age_s: 30
  modules:
    pv_ol_1: {asset_id: pv_ol, module_index: 1, zigbee_name: panellog_ol_1, ieee_address: null}
    pv_ol_2: {asset_id: pv_ol, module_index: 2, zigbee_name: panellog_ol_2, ieee_address: null}
    pv_ul_1: {asset_id: pv_ul, module_index: 1, zigbee_name: panellog_ul_1, ieee_address: null}
    pv_ul_2: {asset_id: pv_ul, module_index: 2, zigbee_name: panellog_ul_2, ieee_address: null}
  actuation_enabled: false
```
IEEE-Adressen beim Commissioning befüllen, ohne eindeutige Zuordnung kein Actuation. Config bestehende forecast.plants.pv_ol/pv_ul modules.module_1/2 umstellen nach Shadow-Validierung:
| Neue Registry (prefix derived.panellog.<module_id>.) | Quelle |
|---|---|
| power_w, voltage_v,current_a, energy_wh | power, voltage,current,energy×1000 |
| temperature_c,poa_w_m2,reference_cell_temperature_c | module_temperature,irradiance,reference_cell_temperature |
| power_expected_w, power_normalized_25c_w, irradiation_wh_m2 | Modell-/Zählerwerte; ×1000 für irradiation |
| sample_time, sample_age_s, boot_id, window_seq, quality_flags, revisions, state, feedback | Snapshot/zeitliche Qualität |
- forecast power_signal=derived.panellog.pv_ol_1.power_w, temperature_signal=...temperature_c, poa_signal=...poa_w_m2, analog 3 weitere. Bestehende derived.pv.* bleibt WR-Quelle. Plant AC weiterhin unabhängig; keine Addition von AC und DC als Ertrag. Keine PanelLog Module als neue eigenständige PV-Assets in bestehender Anlagebilanz zählen. Keine automatische Überschreibung PvTelemetryAssetView.state_for().
- Pro Modul receipt_mono, boot_id/seq, sample_end_ms; initiale Gatewayzeitzuordnung bei live frame (Gateway UTC minus SampleAge/Transportverzögerung, Qualität estimated), Drift/Neu-Boot/Rejoin erkennen. Optional Zigbee Time erst wenn im Coordinator getestet. MQTT retained bei Startup nur Diagnose, GOOD erst neuer live Snapshot; Teil-/Diagnosticreport darf freshness nicht verlängern. Reject duplicate/out-of-order/old boot; on reconnect keine zurückliegenden Kommandos. Pro Gruppe max age 30 s lokal, 90 s Obergrenze bestehender Pipeline, Zeitabgleich DC/AC per Fensterüberlappung (Ziel <=5 s Zeitfehler, sonst kein Training); synchroner Wetterzeitpunkt. Offline/fehlend => NOT_AVAILABLE, alt => STALE, kein Zero. Per-module Timestamp statt plant-inverter Timestamp im neuen Zweig. Persistierter last_qualified key gezielt für Neustart-Deduplikation.
- DC-Summen-AC Vergleich muss Verluste explizit modellieren: Pac_pred = eta(Pdc,V,Temperatur)×sum(Pdc)−P0, clip an AC-Limit; getrennte unabhängige Messung. Erst eta/P0 aus gemeinsam gültigen Fenstern lernen; keine Gleichheitsannahme und keine direkte AC-Validierung mit DC als Target. Modelltraining target domain kennzeichnen. Vergleich Eltern-/Modulforecast weiterhin **AC** auf gleichem Horizont und gleicher Messreferenz prequential; neuer DC-Lerner nutzt measured POA/Temperatur/Pdc. ForecastManager erwartet WeatherPoint und setzt bei POA-Freshness gti_w_m2; in neuem Pfad effective POA nicht erneut IAM/Transposition/Schattierung. Wetter-POA-Modell getrennt halten; ohne Wetter dürfen lokale DC-Parameter aus gültiger POA gelernt werden. Gemeinsame Verschattung nicht automatisch als Wolke interpretieren. Kein Lernen bei OFF/unknown/mismatch, Übergang, 90s nach ON, clipping/frequency curtailment (aboard:avg.fgrid/freq_chglim, Guard-Zustand, AC-Limit), MPPT-Idle, niedrigem G/P, Kalibrier-/Modellwechsel, unstabilen oder nicht gematchten Fenstern. Keine fehlenden Module als 0. POA am Sensorstandort nicht zwingend am gesamten PV-Modul repräsentativ. Modellparameter nur aus qualifizierten unabhängigen Messdaten mit Holdout/Prequential-Vergleich freigeben; Beta-Grenzen und Plausibilität, keine Copyback von automatisch gelernten Sensor-Gains.
- Historie: pro 10-s Fenster lokales SQLite oder vorhandene strukturierte persistente Lernhistorie erweitern; retention Rohdaten 14 Tage initial, 5-min zeitgewichtete Aggregation dauerhaft (min/max/std, valid_duration, gaps, samples, energy delta, revisions, curtailment reason); 4×8640=34560 Samples/Tag (~0.5–1kB je ~17–35 MB/Tag vor DB overhead), Backpressure und begrenzte Batch-Commits. Kein Logging blockiert CAN/CCP. Separate DC/AC energy reconciliation mit counter epochs; coverage der Fenster ausweisen.
- Aktorik zunächst read-only/shadow. Danach eigener PanelLog-Schaltadapter, nicht generischen state-ACK als Bestätigung nutzen. request state mit command_id + lease, warte auf frischen plausiblen feedback passend zu command_id (Timeout 5 s initial); unknown als unbestätigt, max 1 begrenzter Retry nur bewusster idempotenter Auftrag. Bestehender EnergyGuard steuert weiterhin Anlagen, Module als Subaktuatoren einer Anlage mit aggregiertem Istzustand und expliziter Priorität; keine Verdopplung des PV-Meters. OFF-Lease bei gewünschtem OFF erneuern, auch bei unverändertem state. Bei Netz-/Pi-Ausfall läuft Lease aus => BMS/WR-Guard muss unabhängig dimensioniert bleiben. Manuelle HA-Bedienung über state sichtbar, BatteryFlex-AUTO darf nicht mit parallelen unkoordinierten Schreibern kämpfen; definierte authority AUTO/MANUAL, Guard höher priorisiert. Kein automatischer gefährlicher Cutover. Test Storage-Power/Nachtlogik unverändert; PanelLog offline nachts nicht als unabhängiger Beweis PV=0 nutzen (Shelly/WR/Sonnenzeit bleiben).
- Diagnose: Gegenüberstellung G_measured vs G_NWP, P_DC expected/actual, Verhältnis Vmp/I zu Einstrahlung/Temperatur, DC→AC Verluste, clipping/Abschaltung und Drift. Korrelation mehrerer Knoten, keine automatische Diagnose allein aus einem Residuum. Potential energy nicht als reale Erzeugung/Reserve zählen.

## 11. Firmwarestruktur und Implementierungsreihenfolge
Vorhandene firmware/components/poa_soft_i2c wiederverwenden/überarbeiten; keine zweite parallele Treiberimplementierung. Komponenten board, ina237, adc_channels, poa_soft_i2c, calibration, measurement_snapshot, pv_model, energy_counter, shutdown, diagnostics, zigbee; pure C/C++ Numerik getrennt von IDF, CMake host tests; FreeRTOS getrennte bounded tasks: actuator/feedback priorisiert, electrical sampler, thermal/POA worker, snapshot/model/integration, storage worker, Zigbee. ISR nur Event; mutex/queue begrenzt, immutable snapshots, watchdog/heap/stack high-water. Keine Netz-/NVS-I/O in Aktortask. UART CLI status/raw/calibration/config/read/write gated; keine periodische Raw-Flut.
1. Board bring-up, pin tests, INA/ADC, bestehender Treiber korrigieren.
2. Messketten-Kalibrierung und host unit tests, POA R/T und Fehler.
3. Zähler/Persistenz/Boot/Brownout, lokales PV-Modell.
4. Aktor am strombegrenzten separaten Aufbau, danach realer MPPT; keine Freigabe ohne elektrische Prüfung.
5. Z2M converter, HA Discovery, versionierte schema/golden frames; OTA erst nach Partition/Test.
6. BatteryFlex Adapter im Shadow, Datenqualität/DC-AC Modelltrennung, Logger, Python/C golden tests.
7. Validierung vier Knoten; erst dann explizite Schaltfreigabe.

## 12. Abnahmematrix
| ID | Reproduzierbarer Test | Ziel |
|---|---|---|
| T01 | Pin/Netzlistenvergleich und Logikanalysator | 22/23 POA, 6/7 INA, kein falscher GPIO |
| T02 | Referenz U 10/30/45/60V, I 0/1/5/10/13A inkl Vorzeichen, Temperaturdrift | U <=0.5%, I ~1% ab 1A nach Kalibrierung; Fehlerbudget dokumentiert |
| T03 | Präzisions-R für Pt1000 −20/0/25/60/85°C und open/short | Elektronik-Ziel <=0.5K, reale Montageunsicherheit separat; kein bogus Wert |
| T04 | NTC R/T Punkte/ADC-Loading/Rail-Variation | korrekte getrennte TDK-Kurven, Sensitivität dokumentiert |
| T05 | ADS1115 Testvektoren 7501 counts bei 25°C ~1000W/m², 4500 ~600, bei 60°C ~591; Dunkeloffset/NACK/stuck | Ziel <=5% bei kalibrierter definierter Geometrie, nicht garantiert |
| T06 | konstante/rampende positive/negative P/I/G, dt jitter, gap | Integrationsnumerik <=0.1% gegen Referenz; keine gap interpolation |
| T07 | Power-cut während NVS write/UVLO, >=100 Neustarts, counters/epoch | kein stiller Reset, Verlust quantifiziert, keine endlose Schreibschleife |
| T08 | OFF/ON, wiederholte Befehle, lease expiry, reset, unplugged POA, stuck I2C | GPIO18 entsprechend Hardware; keine Toggle/ungeprüfte Bestätigung, max 50 ms Tasklatenz |
| T09 | Echter WR, Leitung, Last-/Temperaturpunkte und isolierte Messung VDS/VGS/INA/3V3 | innerhalb Datenblattgrenzen einschließlich Transienten und SOA, thermische Freigabe separat |
| T10 | Pair/rejoin/Coordinator restart/HA discovery/4 Nodes/weak RF | automatische Wiederverbindung, richtige Einheiten, keine fake measurements, keine Router-Abhängigkeit |
| T11 | Zigbee config fragments duplicate/reorder/drop, invalid NaN/range, reset während commit | alte oder neue Revision vollständig, keine teilweisen writes |
| T12 | Replay retained/duplicate/partial/late/boot-reset/offline JSON | Registry GOOD nur frische valide Samples, DC/AC getrennt |
| T13 | Golden Model C/Python vectors, Parameterwechsel/ungültige G/T/OFF | identisches Ergebnis, keine fabricated expected values |
| T14 | BatteryFlex shadow replay, clipping/frequency/curtailment/weather missing | keine kontaminierten Trainingssamples; alte AC-Planung unverändert |
| T15 | 168h Feldtest inkl Nacht/UVLO/MPPT-Restart, heap/stack/RF | keine ungeklärten Fehler, counter gaps transparent |
| T16 | OTA power cut/invalid image/rollback/UART recovery | bootfähiger vorheriger Stand erhalten |
| T17 | Schutz-/Guard-Ausfalltest mit Lease, Pi/HA/Broker-Ausfall | BMS unabhängig; kein unzulässiges Vertrauen in PanelLog als Schutz |

## 13. Offene Nachweise (nicht durch Schaltplan entscheidbar)
- Tatsächliche Gate-VGS/Schaltspitzen, SOA/Temperatur bei 13–15 A, ADC-Pegel bei MPPT-Transienten, Feedbackschwellen mit konkreten Invertern; hardwareseitiges Fail-ON unveränderlich ohne Schaltungsrevision.
- Energiespeicher-Restzeit bei PGOOD/UVLO, NVS-Verschleiß/Verlust, Nacht-/Schwachlicht-Startstabilität; keine externe Nachtversorgung eingeplant.
- Tatsächliche ADC-Kennlinie/Attenuation und Kanalbelastung, Shunt-Temperaturkorrelation, thermische Abweichung Glas→Zelle, Referenzfenstertransmission vs Winkel, korrigierte POA I2C-Timing/SPS.
- Nameplate 400/405 Wp je Modul, konkrete IEEE/Z2M-/MPPT-Zuordnung, reale Pi-Config, aktuelle Z2M/ESP SDK-Version, gültiger Hersteller-Code und finaler wire-ID-Plan; Versions-/Partitionierungstest vor Implementierung.
- Entscheidung über automatische Schaltfreigabe erst nach unabhängiger Guard-Prüfung. Diese Spezifikation implementiert weder Firmware noch Pi-Änderungen.

## Primärquellen
- [INA237](https://www.ti.com/lit/ds/symlink/ina237.pdf) (Register, ADC-Konfiguration, Messgrenzen).
- [ADS1115](https://www.ti.com/lit/ds/symlink/ads1115.pdf), [LM5163](https://www.ti.com/lit/ds/symlink/lm5163.pdf), [P82B715](https://www.ti.com/lit/ds/symlink/p82b715.pdf).
- [ESP32-C6-WROOM-1](https://www.espressif.com/sites/default/files/documentation/esp32-c6-wroom-1_wroom-1u_datasheet_en.pdf), [ESP-IDF ADC calibration](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c6/api-reference/peripherals/adc_calibration.html), [ESP Zigbee SDK](https://docs.espressif.com/projects/esp-zigbee-sdk/en/latest/).
- [KXOB25-14X1F](https://www.digikey.com/htmldatasheets/production/3648849/0/0/1/kxob25-14x1f-tr.pdf), TDK R/T-Tabellen exakt für NTCG103JF103FT1 und NTCG163JF103FT1S (siehe Schaltungsdokumente).
- [Zigbee2MQTT external converters](https://www.zigbee2mqtt.io/advanced/more/external_converters.html), [Home Assistant integration](https://www.zigbee2mqtt.io/guide/usage/integrations/home_assistant.html).

## Implementierungsstand Phase 5 (v0.2.0)
Siehe [Zigbee-/OTA-Inbetriebnahme und konkretes Protokoll](../firmware/ZIGBEE.md). Abweichungen für Laborstand: 56-Byte Octet-String-Fragmente mit binary64 statt Integer-Scaling, vollständiger aktueller Snapshot statt zeitgewichtetes Fenster, actuator nur über validierte Herstellercluster-Transaktion statt parallel ungeschütztem Standard-OnOff-Cluster. Factory-new hat 180 s Join-Fenster bei Boot, kein Pairing über Power-Cycle-Muster. Die realen Netz-, OTA- und Aktor-Abnahmen sowie BatteryFlex-Integration ausstehend.
