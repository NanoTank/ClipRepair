# Architektur

## Kernbibliothek und CLI

Die Kernbibliothek stellt die öffentliche Versionsschnittstelle und Quellframe-Analyse bereit. CMake verwaltet die Version und verwendet denselben positionsunabhängigen Objektcode für beide Bibliotheksvarianten. Die CLI verarbeitet Argumente, ruft die Bibliothek auf und kümmert sich um Terminaldarstellung und Ausgabepfade.

P1 wählt den bevorzugten Videostream einer lokalen Datei über libavformat und verarbeitet die von libavcodec ausgegebenen Frames in Darstellungsreihenfolge. Die öffentliche Schnittstelle enthält weder FFmpeg-Typen noch Decoderzustand. Die interne Bildmessung verarbeitet jeweils einen übergebenen Frame. Eine spätere Einspeisung durch externe Anwendungen kann diese Messung hinter einem anderen Eingabepfad wiederverwenden.

Die exakte Messung prüft die unskalierten aktiven Farb- und Alphadaten. Eine übereinstimmende CRC-32-Prüfsumme wird durch Vergleich der aktiven Daten abgesichert. Die getrennte numerische Ähnlichkeitsmessung verwendet über libswscale erzeugte Graubilder. Während der Analyse bleiben nur der jeweils benötigte Bildzustand und kompakte Messwerte im Speicher. JSON und CSV enthalten die Quellframe-Indizes und die zugehörigen Zeitstempel im ausgewählten Stream. Die Bibliothek behandelt Zeitstempel- und Bildmesswerte als Beobachtungen für spätere Erkennung.

## Erkennungsplugins ab P2

Jeder Algorithmus wird als eigenständiges C++20-Plugin in einer eigenen Implementierungsdatei unter `algorithms/` entwickelt. Bei Bedarf hat er einen eigenen Header. Ein separates CMake-Target baut sein Shared Object standardmäßig nach `plugins/algorithms/` relativ zum Build- oder Installationsverzeichnis. Kernbibliothek und CLI kennen keine konkreten Algorithmen. Ein neues Plugin benötigt weder einen Neubau von Kernbibliothek und CLI noch Änderungen an anderen Algorithmen oder der Detection Chain. Ein Plugin kann bei unveränderter Plugin-API durch Austausch seiner `.so`-Datei unabhängig aktualisiert werden.

Der Linux-Loader erkennt Plugins automatisch im vorgesehenen Verzeichnis. Zusätzliche Suchpfade sind konfigurierbar. `dlopen` und `dlsym` werden ausschließlich für Plugins in vorgesehenen oder ausdrücklich angegebenen vertrauenswürdigen Verzeichnissen verwendet. Die gemeinsame C-ABI wird öffentlich dokumentiert und versioniert. Die ABI verwendet keine STL-Objekte und lässt keine C++-Exceptions über die Grenze gelangen. Die Dokumentation legt für jede Übergabe Besitz, Lebensdauer und Freigabe fest. Vor der Ausführung prüft der Loader die API-Kompatibilität. Inkompatible APIs, defekte Plugins und doppelte Plugin-IDs erhalten verständliche Diagnosen.

Jedes Plugin liefert eine eindeutige Algorithmus-ID, einen Anzeigenamen, seine Algorithmusversion, die Plugin-API-Version, Urheber, Beschreibung, Standardpriorität und unterstützte Konfigurationsparameter. Eigene Algorithmen erhalten eindeutige NanoTank-Namen. Kadenzlängen, Phasen und Frameraten werden aus den Daten ermittelt.

### Erweiterbarer Data Provider

Die öffentliche C-ABI stellt Analysedaten über einen erweiterbaren, typisierten Data Provider mit stabilen, dokumentierten Datenschlüsseln und versionierten Datenschnittstellen bereit. Neue Messwerte, Eingabeparameter und Datenkategorien ergänzen den Data Provider ohne inkompatible Änderung der ABI. Jedes Plugin deklariert erforderliche und optionale Daten sowie die jeweils unterstützten Versionen. Der Data Provider unterscheidet eindeutig zwischen fehlenden Daten zu einem bekannten Schlüssel, unbekannten Schlüsseln und ungültigen Daten. Vollständige Messwertarrays und zusammenhängende Bereiche sind effizient als Block zugänglich. Die ABI legt ihre Lebensdauer und den Speicherbesitz fest. Algorithmusspezifische Parameter lassen sich unabhängig vom ABI-Layout ergänzen.

Der Data Provider berücksichtigt folgende Datenkategorien.

- Containerinformationen sowie Codec- und Streaminformationen
- Farbraum, Farbbereich, Farbtiefe, Chromasubsampling und HDR-Metadaten
- Framerate, Zeitbasis und Zeitstempel
- Framebezogene Eigenschaften
- Numerische Messwerte und Messwertarrays
- Optionale künftige Bilddaten und Zusatzinformationen

ClipRepair-Version, Plugin-ABI-Version, Algorithmusversion und Messwertversionen werden getrennt geführt. Ein dokumentierter Datenschlüssel behält für eine veröffentlichte Version Typ, Einheit und Semantik. Änderungen an dieser Definition brauchen eine eigene Version. Der Host priorisiert die Abwärtskompatibilität und bewahrt die dokumentierte Semantik bestehender Schnittstellen und Messwerte. Die öffentliche ABI verwendet keine FFmpeg-internen Datentypen. Die LGPL-Plugin-API bleibt vollständig unabhängig von der GPL-Kernbibliothek. Die konkrete Schnittstellendefinition erfolgt vor der Implementierung von P2.

## Detection Chain und Berichte ab P2

Die Detection Chain arbeitet als konfigurierbare Chain of Responsibility ausschließlich über die Plugin-Schnittstelle. Alle unabhängigen Plugins erhalten dieselbe Quellframe-Analyse. Reihenfolge, Aktivierung, Parameter und Konfidenzschwellen sind konfigurierbar. Einzelne Plugins sind gezielt ausführbar. Ein Vergleichsmodus führt sämtliche Algorithmen aus.

Ein Algorithmusergebnis enthält Status, Konfidenzwert, erkannte Kadenzabschnitte, konkrete Duplikatkandidaten, Abdeckung des Clips sowie Unsicherheiten und Widersprüche. Die Chain endet erst bei erforderlicher Konfidenz, vollständiger Abdeckung und ohne relevante Widersprüche. Bei unzureichenden oder nur teilweise brauchbaren Ergebnissen wird der nächste Algorithmus berücksichtigt. Unsichere Befunde können ohne Entscheidung bleiben. Alle ausgeführten Algorithmen und ihre Ergebnisse werden protokolliert. Der erfolgreiche Algorithmus wird namentlich ausgegeben und mit ID, Name und Version im Analysebericht festgehalten.

Die maschinenlesbaren Berichte speichern Kadenzen, Phasen, Kadenzwechsel, Duplikatindizes, Konfidenzwerte, Algorithmusinformationen und Quellidentifikation. Eine abgeschlossene Analyse soll später ohne erneutes Decodieren für Reparaturen nutzbar sein.

Ein allgemeines Befundmodell unterstützt eindeutige Fehlertypen, betroffene Framebereiche, Konfidenzwerte und optionale typisierte Zusatzinformationen. Weitere Fehlertypen und Zusatzinformationen sind ohne inkompatible Erweiterung der Plugin-ABI möglich. Der Bericht speichert auch Befunde mit Fehlertypen, für die ClipRepair noch keine Reparatur unterstützt.

## FFmpeg-Befehlsgenerator ab P2

Bei einer ausreichend zuverlässigen und sicher bereinigbaren Kadenz erzeugt ClipRepair zwei vollständige FFmpeg-Befehle. Der erste bearbeitet einen repräsentativen, standardmäßig 20 Sekunden langen Testausschnitt möglichst nahe der Clipmitte. Der zweite bearbeitet den vollständigen Clip. Die CLI zeigt beide Befehle im Terminal an und kann sie optional als Shell-Skripte speichern. Standardausgabe ist verlustfreies FFV1 in MKV. Der Ausschnitt enthält standardmäßig kein Audio. Für den vollständigen Clip wird Audio möglichst unverändert und synchron kopiert.

Die Auswahl der entfernten Frames entspricht exakt dem Erkennungsergebnis. Im Ausschnitt werden globale Frameindizes und Kadenzphasen korrekt auf lokale Indizes abgebildet. FFmpeg darf keine weiteren Frames entfernen oder erzeugen. Interpolation, unzulässige Änderungen der Cliplänge und pauschale CFR-Konvertierung bei VFR oder inkompatiblen Kadenzabschnitten bleiben ausgeschlossen. Unsichere Befunde lösen ungefragt keine Reparatur aus. Wenn kein sicherer Befehl erzeugbar ist, meldet ClipRepair dies ausdrücklich. Reparaturplanung und automatische Ausführung folgen in P5.

## Komponentenlizenzen

GPL-3.0-or-later gilt für CLI, statische und dynamische Kernbibliothek, FFmpeg-Anbindung und die gemeinsame Quellframe-Analyse. Künftig gehören Plugin-Loader, Detection Chain sowie Reparaturplanung und -ausführung ebenfalls zum GPL-Teil. [GNU GPL v3](../COPYING)

LGPL-3.0-or-later gilt für die künftige öffentliche Algorithmus-Plugin-API, eigenständige Algorithmus-Plugins, das Plugin-SDK und gemeinsame Hilfsfunktionen, die ausschließlich eigenständige Algorithmen benötigen. Diese Komponenten bleiben unabhängig von GPL-Komponenten verwendbar. Algorithmus-Plugins dürfen weder gegen die GPL-Kernbibliothek linken noch GPL-lizenzierten ClipRepair-Code übernehmen. Der Host stellt die gemeinsamen Analysedaten über die versionierte C-ABI bereit. [GNU LGPL v3](../LICENSE)

P1 verwendet die lokal installierten Shared Libraries libavformat, libavcodec, libavutil und libswscale. GPL-konfigurierte FFmpeg-Bibliotheken sind für die GPL-Komponenten zulässig. Vor Binärveröffentlichungen müssen die konkrete FFmpeg-Konfiguration, ihre Drittbibliotheken und alle weiteren Lizenzabhängigkeiten des kombinierten Builds geprüft werden. [FFmpeg-Lizenzhinweise und Prüfliste](https://ffmpeg.org/legal.html)
