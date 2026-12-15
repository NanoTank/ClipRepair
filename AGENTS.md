# Entwicklungsregeln für NanoTank ClipRepair

- Zuverlässigkeit hat Vorrang vor Funktionsumfang.
- Bearbeite ausschließlich die ausdrücklich freigegebene Entwicklungsphase. Erweitere den Funktionsumfang nur nach Freigabe und ändere keine Dateien außerhalb dieses Repositorys.
- Halte Bibliothek und CLI getrennt. Trenne Erkennung und Reparatur strikt.
- Lasse im Zweifelsfall intakte Frames unverändert. Programmiere keine Kadenzen oder Frameraten fest ein.
- Committe niemals private Videodateien oder daraus gewonnene Messdaten.
- Verwende NanoTank <2279938+NanoTank@users.noreply.github.com> als einzige öffentliche Entwickleridentität. Bewahre ursprüngliche Upstream-Urheberangaben und technisch notwendige Dienstidentitäten. Halte private Angaben aus Code, Git-Metadaten, Dokumentation, Protokollen und Artefakten fern.
- Verwende GPL-3.0-or-later für CLI, statischen und dynamischen Kern, FFmpeg-Anbindung, Quellframe-Analyse, Plugin-Loader, Detection Chain sowie Reparaturplanung und -ausführung. Verwende LGPL-3.0-or-later für die öffentliche Algorithmus-Plugin-API, eigenständige Algorithmus-Plugins, das Plugin-SDK und nur für eigenständige Algorithmen benötigte Hilfsfunktionen.
- Halte LGPL-Komponenten unabhängig von GPL-Komponenten. Ein Algorithmus-Plugin darf weder gegen den GPL-Kern linken noch GPL-lizenzierten ClipRepair-Code übernehmen. Die Kommunikation erfolgt über die versionierte C-ABI. GPL-konfigurierte FFmpeg-Bibliotheken sind für die GPL-Komponenten zulässig. Prüfe vor Binärveröffentlichungen sämtliche Lizenzabhängigkeiten.
- Verwende keine automatische GitHub Actions CI. Führe Tests grundsätzlich lokal und gezielt aus. Vermeide unnötige Builds, Testwiederholungen und Benchmarks.
- Jede Entwicklungsphase benötigt eine ausdrückliche Abnahme. Aktualisiere [docs/STATUS.md](docs/STATUS.md) nach jeder abgeschlossenen Phase.
- Commits, Pushes, Tags und Releases benötigen jeweils eine ausdrückliche Freigabe. Prüfe vor jedem Commit und Push die wirksame Autoren- und Committer-Identität mit `git var GIT_AUTHOR_IDENT` und `git var GIT_COMMITTER_IDENT`. Brich bei Abweichungen ab. Prüfe vor einem Push die vorgesehenen Inhalte, Metadaten und Refs auf private Angaben.
- Entferne eindeutig zuordenbare, reproduzierbare und entbehrliche Entwicklungsartefakte nach der letzten Nutzung. Bewahre ausdrücklich angeforderte Abnahmeartefakte bis zur Abnahme auf. Erfasse die belegten Bytes vor und nach der Bereinigung.
