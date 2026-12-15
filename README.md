# NanoTank ClipRepair

NanoTank ClipRepair ist eine eigenständige C++20-Bibliothek mit CLI für die Analyse zeitlicher Videofehler. P1 erfasst Quellframes und misst Unterschiede zwischen benachbarten Frames. Diese Messwerte bilden die Grundlage für die spätere Duplikat- und Kadenzerkennung.

## Lokal bauen und prüfen

Für Linux x86_64 werden ein C++20-Compiler, CMake ab 3.20, ein lokales Buildwerkzeug, `pkg-config` und die FFmpeg-Entwicklungspakete benötigt. CMake prüft die Mindestversionen der Module `libavformat`, `libavcodec`, `libavutil` und `libswscale`. Das Programm `ffmpeg` dient im optional registrierten P1-Smoke-Test ausschließlich zur Erzeugung des synthetischen Testclips.

```sh
cmake -S . -B build/p1 -DCMAKE_BUILD_TYPE=Release
cmake --build build/p1 --parallel
ctest --test-dir build/p1 --output-on-failure
```

Der Build erzeugt `build/p1/cliprepair`, `build/p1/libcliprepair.a` und `build/p1/libcliprepair.so`. Im eigenen CMake-Projekt lassen sich die Ziele `cliprepair_static` und `cliprepair_shared` verwenden. Die öffentlichen Header `<cliprepair/version.hpp>` und `<cliprepair/analysis.hpp>` stellen Versionsabfrage, Analyse und Berichterstellung bereit.

## CLI

```sh
build/p1/cliprepair --help
build/p1/cliprepair --about
build/p1/cliprepair --version
build/p1/cliprepair analyse INPUT
build/p1/cliprepair analyse INPUT --report REPORT.json --csv FRAMES.csv --analysis-width 640 --quiet
```

Ein Aufruf ohne Argumente zeigt die Hilfe. `--no-banner` blendet den Schriftzug aus. `--no-color` und ein nichtleerer Wert für `NO_COLOR` deaktivieren ANSI-Farben. Bei umgeleiteter Ausgabe bleiben Farben aus. Fehlerhafte Argumente liefern Exitcode 2.

Die Analyse arbeitet auf einer lokalen Quelldatei und verwendet den von FFmpeg bevorzugten Videostream. `--analysis-width` begrenzt die Breite des Luminanzbilds bei beibehaltenem Pixelraster-Seitenverhältnis. Die Standardbreite beträgt 640 Pixel. Kleinere Frames werden in Originalgröße gemessen. Mit `--quiet` entfallen die laufenden CLI-Statusmeldungen und die Zusammenfassung. Berichte werden in neue Dateien geschrieben. Das Ausgabedateisystem muss Hardlinks für die Veröffentlichung fertig geschriebener Berichte unterstützen. Vorhandene Dateien einschließlich der Quelle werden vor Überschreiben geschützt.

### Berichtsformat

Der JSON-Bericht mit `schema_version` 1 enthält Programmversion, Analyseparameter, Quellinformationen, Zusammenfassung und einzelne Framemesswerte. Die CSV-Datei enthält dieselben Framemessfelder in Tabellenform. Beide Formate referenzieren denselben ausgewählten Videostream und verwenden nullbasierte Indizes in Darstellungsreihenfolge. `pts` bezeichnet den vom Decoder gelieferten PTS. `best_effort_timestamp` wird separat im selben Stream-Zeitraster gespeichert. Die Sekundenwerte verwenden zuerst den Best-Effort-Timestamp und ersatzweise den PTS. Die Zeitposition bleibt auf den Zeitursprung des Streams bezogen. Fehlende Werte erscheinen als `null` in JSON und als leeres Feld in CSV. Abweichende PTS und Best-Effort-Werte sowie nicht streng aufsteigende Zeitpositionen werden gesondert markiert.

Die Prüfsumme ist eine vorzeichenlose CRC-32 über die aktiven Bilddaten. Ein Luminanzunterschied von null kann auch bei unterschiedlichen Farbkanälen auftreten. Bei geändertem Pixellayout ist der Luminanzvergleich zum Vorgänger nicht verfügbar. CFR- und VFR-Angaben sind Hinweise auf Basis der beobachteten Intervalle. Die Berichte enthalten keinen Quelldateipfad. Private Aufnahmen und daraus erzeugte Berichte gehören nicht ins Repository.

## Dokumentation und Lizenz

- [Architektur](docs/ARCHITECTURE.md)
- [Entwicklungsphasen](docs/ROADMAP.md)
- [Entwicklungsstand](docs/STATUS.md)

| Lizenz | Komponenten |
| --- | --- |
| [GPL-3.0-or-later](COPYING) | CLI, statische und dynamische Kernbibliothek, FFmpeg-Anbindung, gemeinsame Quellframe-Analyse. Künftig gehören auch Plugin-Loader, Detection Chain sowie Reparaturplanung und -ausführung dazu. |
| [LGPL-3.0-or-later](LICENSE) | Künftige öffentliche Algorithmus-Plugin-API, eigenständige Algorithmus-Plugins, Plugin-SDK und ausschließlich von eigenständigen Algorithmen benötigte gemeinsame Hilfsfunktionen. |

LGPL-Komponenten bleiben unabhängig von den GPL-Komponenten verwendbar. Algorithmus-Plugins kommunizieren über die versionierte C-ABI. Sie dürfen weder gegen die GPL-Kernbibliothek linken noch GPL-lizenzierten ClipRepair-Code übernehmen. Die Urheberangabe steht in [COPYRIGHT](COPYRIGHT).

GPL-konfigurierte FFmpeg-Bibliotheken sind für die GPL-Komponenten zulässig. Die Prüfung sämtlicher Lizenzabhängigkeiten bleibt vor jeder Binärveröffentlichung erforderlich. [FFmpeg-Lizenzhinweise](https://ffmpeg.org/legal.html)
