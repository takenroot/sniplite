<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite-Symbol">

# sniplite

**Extrem leichtes, schnelles Screenshot- und Pin-Tool**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-1677e5?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![Version](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=Version&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![System](https://img.shields.io/badge/System-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#download) [![Lizenz](https://img.shields.io/badge/Lizenz-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly-Wochenrangliste" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly-Tagesrangliste" width="250" height="55"></a>

[**Download**](#download) | [Wichtige Tastenkürzel](#wichtige-tastenkürzel) | [Leistungsvergleich](#leistungsvergleich)

<img src="../pics/demo-edit.png" alt="Einen Bereich wählen und direkt darauf Kreise, Pfeile, Text und Nummern zeichnen" width="66%">
<br>
<img src="../pics/demo-select.png" alt="Vor der Aufnahme wird das Fenster oder Element unter der Maus erkannt; die Lupe zeigt Pixel und Farben" width="32.5%"> <img src="../pics/demo-pin.png" alt="Einen Screenshot oder Text über allen Fenstern anheften; das Mausrad zoomt" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="Den Text der Auswahl lesen; eine Tabelle behält ihre Spalten" width="66%">
<br>
<img src="../pics/demo-long.png" alt="Eine Seite scrollen: daraus wird ein einziger langer Screenshot" width="66%">

</div>

## Merkmale

- **Schnell**: gezielt für moderne x86_64-CPUs und modernes Windows optimiert
- **Schlank**: Ziel bleibt dauerhaft unter 500 KiB — ganz ohne zusätzliche Laufzeiten
- **Anheften**: Screenshots und Text über allen Fenstern anpinnen, per Mausrad zoomen
- **Markieren**: Pfeile, Formen, Text, Verpixeln, Spotlight, Lupe, Pipette
- **Bearbeiten**: vorhandene Markierungen nachträglich ändern und Ebenen ordnen
- **OCR**: Offline-Erkennung für Text und Tabellen (optional)
- **Scrollaufnahme**: scrollt automatisch und fügt die Seite live zusammen
- **Aufnahme**: Bereichsaufnahme als MP4, WMV und GIF
- **Sauber**: kostenlos, Open Source, werbefrei, keine Telemetrie
- **Mehrsprachig**: 8 Sprachen integriert, folgt standardmäßig Windows

> [!IMPORTANT]
> Viele Bedienkonzepte dieses Projekts sind von Snipaste inspiriert — die Bedienung dort ist einfach zu gut. Großer Respekt an den Entwickler von Snipaste.

## Download

Installer oder portable Version unter [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) holen.

- **Standard-Installer**: `sniplite_win_setup_amd64.exe`
- **Portabel**: `sniplite_<Version>_portable_x64.exe`
- **Portabel mit OCR**: `sniplite_<Version>_portable_with_OCR_x64.exe`

Nach der Installation ist die Programmdatei identisch zur portablen Version — sniplite erkennt eine Installation schlicht daran, ob die sonst reine Marker-Datei `sniplite.com` vorhanden ist.

Updates, Autostart und der In-App-OCR-Download sind in der portablen Version deaktiviert, um seltsame Probleme zu vermeiden. Bei Bedarf einfach manuell einrichten.

## Kompatibilität

- **System**: Windows 10 2004+
- **Architektur**: nur x86-64 (amd64)
- **Anzeige**: mehrere Monitore, gemischte DPI-Skalierung und HDR
- **Abhängigkeiten**: keine zusätzlichen Laufzeiten
- **Einschränkungen**: Aufnahme immer nur auf einem Monitor; DRM-geschützte Inhalte werden nicht aufgenommen

## Wichtige Tastenkürzel

| Taste | Aktion |
| --- | --- |
| `F1` | Aufnahme starten |
| `F3` | Zwischenablage anheften (Bild oder Text) |
| `Shift+F3` | Alle Pins ein- / ausblenden |
| `F4` | Aufnehmen & OCR (OCR-Modul nötig) |
| `Enter` | Kopieren |
| `Ctrl+S` | Speichern |
| `Ctrl+T` / `Mittelklick` | Direkt anheften |
| `Ctrl+L` | Scrollaufnahme |
| 工具栏 | 将所选区域录制为 MP4 / WMV / GIF |
| `Esc` | Abbrechen |

Rechtsklick aufs Tray-Symbol → **Einstellungen** für weitere Kürzel und Optionen. Fast alle sind anpassbar.

<img src="../pics/ui/en.png" alt="sniplite-Einstellungen" width="66%">

## Befehlszeile

Läuft in Terminal und Skripten — installiert wie portabel. `sniplite help` zeigt die Hilfe.

| Befehl | Aktion |
| --- | --- |
| `sniplite capture` | Interaktive Aufnahme (wie `F1`) |
| `sniplite capture --full --out a.png` | Vollbild direkt in Datei speichern |
| `sniplite capture --rect 0,0,800,600` | Bereich direkt in die Zwischenablage |
| `sniplite capture --wait --once` | Auf Abschluss warten; danach beenden, falls neu gestartet |
| `sniplite pin [Bild]` | Bild anheften (ohne Pfad: Zwischenablage) |
| `sniplite pick` | Pipette öffnen |
| `sniplite ocr [--copy]` | Bereich für OCR wählen (`--copy` kopiert sofort) |
| `sniplite settings [Seite]` | Einstellungen öffnen (`ocr`, `hotkeys`, `record` …) |
| `sniplite update [--install]` | Nach Updates suchen (`--install` installiert direkt) |
| `sniplite status` / `quit` / `version` | Status / Beenden / Version |

<sub>Die Befehlszeile wird in künftigen Versionen weiter ausgebaut.</sub>

- **Ausgaben kombinieren**: `capture` verbindet `--out <Datei|Ordner>`, `--clip` und `--pin`
- **Skriptfreundlich**: `--json`-Ausgabe und feste Exitcodes (`0` ok, `6` abgebrochen …)
- **Kurz umschalten**: `sniplite start --gdi` für den sparsamen Modus, `--dxgi` für den schnellsten

## Leistungsvergleich

| Werkzeug | Download | Leerlauf-RAM | Hotkey → bereit |
| --- | --- | --- | --- |
| **sniplite** | 0,4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | k. A. |
| ShareX 22.4.0 | 139 MB | 58 MB | k. A. |

<sub>Grober Test, nur zur Orientierung.</sub>

## Selbst kompilieren

[w64devkit](https://github.com/skeeto/w64devkit) (oder MinGW-w64) und [NSIS 3 Unicode](https://nsis.sourceforge.io/) in den `PATH` legen und `build.bat` ausführen.

## Lizenz

Open Source unter der [MIT](../LICENSE)-Lizenz.

Die Hauptdatei nutzt nur Windows-Systembibliotheken. Das optionale Offline-OCR-Modul enthält:

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) (MIT) und die [VC++-Laufzeit](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)
- PP-OCRv6-Modelle von [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) (Apache 2.0), ONNX-Konvertierung von [RapidOCR](https://github.com/RapidAI/RapidOCR)
