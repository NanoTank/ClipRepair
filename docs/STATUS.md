# Entwicklungsstand

## P0 – Projektgrundlage

P0 ist umgesetzt, lokal geprüft und ausdrücklich abgenommen.

- Ein lokaler CMake-Release-Build unter Linux x86_64 hat die CLI sowie die statische und die dynamische Bibliothek erzeugt.
- Die beiden CTest-Smoke-Tests für die Versionsschnittstelle und die CLI waren erfolgreich. Die Bannerfarben, `NO_COLOR` und `--no-color` wurden zusätzlich am Pseudoterminal geprüft.

## P1 – Quellframe-Analyse

P1 ist umgesetzt und fachlich abgenommen. Die manuelle Prüfung mit einem realen Clip bestätigte, dass sich die erwartete Kadenz in den numerischen Messdaten nachvollziehen lässt.

- Die Analyse decodiert den gewählten Videostream über libavformat 62.3.100, libavcodec 62.11.100, libavutil 60.8.100 und libswscale 9.1.100. Die CLI erstellt eine versionierte JSON-Datei und optional einen CSV-Bericht.
- Der lokale Release-Build erzeugte CLI und beide Bibliotheksvarianten. Beide P0-Smoke-Tests und der P1-Smoke-Test bestanden. Der synthetische FFV1-Clip prüft fünf Frames, zwei exakte Wiederholungen, definierte Zeitstempel, einen reinen Farbunterschied, eine numerische Luminanzdifferenz und den Schutz der Quelldatei.
- Die aktuellen Komponenten stehen unter GPL-3.0-or-later. Die künftige öffentliche Algorithmus-Plugin-API, eigenständige Algorithmus-Plugins, das Plugin-SDK und ausschließlich für diese Algorithmen benötigte Hilfsfunktionen sind unter LGPL-3.0-or-later vorgesehen. Die Trennung über die versionierte C-ABI ist in Architektur und Roadmap dokumentiert.
- Offener Punkt ist die Veröffentlichung von Berichten auf Dateisystemen ohne Hardlink-Unterstützung. Die Lizenzabhängigkeiten bleiben vor einer Binärveröffentlichung zu prüfen.
