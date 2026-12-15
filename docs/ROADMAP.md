# Entwicklungsphasen

| Phase | Ziel |
| --- | --- |
| P0 | Projektgrundlage |
| P1 | Quellframe-Analyse mittels FFmpeg/libav |
| P2 | Adaptive Duplikat- und Kadenzerkennung |
| P3 | Wechselnde Kadenzen, sporadische Duplikate, VFR und Unsicherheiten |
| P4 | Praktische Abnahme der Duplikaterkennung |
| P5 | Reparaturplanung und parametergesteuerte FFmpeg-Ausgabe |
| P6 | Release 0.1.0 |

## Verbindlicher Umfang ab P2

- Alle Erkennungsalgorithmen werden als unabhängig baubare und aktualisierbare C++20-Plugins unter `algorithms/` entwickelt. Jedes Plugin hat eigene Quelldateien und ein CMake-Target. Die `.so`-Dateien liegen standardmäßig in `plugins/algorithms/` im Build- oder Installationsverzeichnis. Neue Plugins erfordern keine Änderungen oder Neubauten von Kern, CLI, Detection Chain oder vorhandenen Plugins.
- P2 führt die öffentliche, versionierte C-ABI, den Linux-Loader mit automatischer Erkennung und konfigurierbaren vertrauenswürdigen Suchpfaden sowie die Detection Chain über Plugin-Metadaten ein. Die ABI schließt STL-Objekte und Exceptions aus und definiert den Speicherbesitz. Der Loader prüft Kompatibilität, defekte Plugins und doppelte IDs vor der Ausführung. Metadaten enthalten ID, Anzeigename, Algorithmus- und API-Version, Urheber, Beschreibung, Standardpriorität und Parameter.
- Vor der Implementierung von P2 wird die konkrete C-ABI definiert. Ein typisierter Data Provider mit stabilen Schlüsseln und versionierten Datenschnittstellen unterstützt erweiterbare Eingabedaten und Algorithmusparameter, deklarierte Pflicht- und optionale Daten, getrennte Zustände für fehlende, unbekannte und ungültige Daten sowie Blockzugriff auf Messwertarrays und Datenbereiche. ClipRepair-Version, Plugin-ABI-Version, Algorithmusversion und Messwertversionen werden getrennt geführt. Abwärtskompatibilität und unveränderte Semantik bereits veröffentlichter Schnittstellen und Messwerte haben Vorrang. FFmpeg-interne Typen bleiben außerhalb der öffentlichen ABI.
- Hostseitige Komponenten einschließlich Plugin-Loader, Detection Chain und späterer Reparatur stehen unter GPL-3.0-or-later. Die öffentliche Plugin-API, eigenständige Algorithmus-Plugins, das künftige Plugin-SDK und ausschließlich für diese Algorithmen benötigte Hilfsfunktionen stehen unter LGPL-3.0-or-later. Diese Komponenten bleiben ohne GPL-Code oder Link gegen die GPL-Kernbibliothek verwendbar. Die versionierte C-ABI definiert ihre Kommunikation mit dem Host. Vor Binärveröffentlichungen werden sämtliche Lizenzabhängigkeiten geprüft.
- Die Chain verwendet dieselbe Quellframe-Analyse für alle Plugins. Reihenfolge, Aktivierung und Konfidenzschwellen sind konfigurierbar. Sie unterstützt gezielte Ausführung und Vergleich aller Algorithmen. Ein Ergebnis enthält Status, Konfidenz, Kadenzabschnitte, Duplikatkandidaten, Unsicherheiten, Widersprüche und Abdeckung. Die Chain beendet die Suche bei voller Abdeckung, ausreichender Konfidenz und ohne relevante Widersprüche. Andernfalls berücksichtigt sie den nächsten Algorithmus und lässt unsichere Entscheidungen offen. Alle ausgeführten Algorithmen werden mit Ergebnissen protokolliert. Eigene Algorithmen erhalten eindeutige NanoTank-Namen. Die Erkennung verwendet keine fest vorgegebenen Kadenzlängen, Phasen oder Frameraten.
- Berichte erfassen den erfolgreichen Algorithmus mit ID, Name und Version sowie Kadenzen, Phasen, Kadenzwechsel, Duplikatindizes, Konfidenz und Quellidentifikation. Abgeschlossene Analysen sollen für Reparaturen ohne erneutes Decodieren nutzbar sein.
- Das erweiterbare Befundmodell speichert eindeutige Fehlertypen, Framebereiche, Konfidenz und optionale typisierte Zusatzinformationen. Berichte erhalten auch unbekannte Fehlertypen, für die noch keine Reparatur verfügbar ist.
- P2 erzeugt bei sicher bereinigbarer Kadenz zwei ausführbare FFmpeg-Befehle für einen repräsentativen Ausschnitt nahe der Clipmitte und den vollständigen Clip. Der Ausschnitt dauert standardmäßig 20 Sekunden und enthält kein Audio. Beide Befehle werden angezeigt und optional als Shell-Skripte gespeichert. Standard ist verlustfreies FFV1 in MKV. Vollständige Clips behalten Audio möglichst unverändert und synchron. Der Generator setzt die erkannten Frameindizes und Phasen exakt um und bildet sie im Ausschnitt korrekt auf lokale Indizes ab. Zusätzliche Frameentfernungen, Frameerzeugung, Interpolation, Änderungen der Cliplänge ohne fachliche Grundlage und pauschales CFR bei VFR oder inkompatibler Kadenz bleiben ausgeschlossen. Ist kein sicherer Befehl möglich, meldet ClipRepair dies. P5 führt Reparaturen automatisch aus.

Weitere Detektoren, Interpolation, GPU-Beschleunigung und Integration in andere Anwendungen kommen erst nach Version 0.1.0 in Betracht. Die bestehende Kadenzerkennung in Shotcut bleibt unangetastet.

Die Berichtsdateien sollen später auch auf Dateisystemen ohne Hardlink-Unterstützung sicher veröffentlicht werden können. Der Schutz bestehender Dateien muss dabei erhalten bleiben.
