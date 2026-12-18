<div align="center">

<img src="../pics/icon.png" width="96" alt="icono de sniplite">

# sniplite

**Herramienta ultraligera y rápida para capturar pantalla y fijar imágenes**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-1677e5?style=flat-square)](README.es.md)

[![versión](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=versi%C3%B3n&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![sistema](https://img.shields.io/badge/sistema-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#descargar) [![licencia](https://img.shields.io/badge/licencia-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Clasificación semanal de Assembly" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Clasificación diaria de Assembly" width="250" height="55"></a>

[**Descargar**](#descargar) | [Atajos básicos](#atajos-básicos) | [Comparativa](#comparativa)

<img src="../pics/demo-edit.png" alt="Selecciona una zona y dibuja encima círculos, flechas, texto y números" width="66%">
<br>
<img src="../pics/demo-select.png" alt="Antes de capturar, se detecta la ventana o el control bajo el cursor; la lupa muestra píxeles y colores" width="32.5%"> <img src="../pics/demo-pin.png" alt="Fija en pantalla una captura o un texto; la rueda hace zoom" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="Lee el texto de la selección; una tabla conserva sus columnas" width="66%">
<br>
<img src="../pics/demo-long.png" alt="Desplaza una página y se convierte en una sola captura larga" width="66%">

</div>

## Características

- **Rápido**: optimizado para x86_64 y Windows modernos, sacándoles todo el partido
- **Ligero**: siempre con el objetivo de bajar de 500 KiB, sin runtimes extra
- **Fijar**: fija capturas o texto siempre encima, con zoom en la rueda
- **Anotar**: flechas, formas, texto, mosaico, foco, lupa y cuentagotas
- **Editar**: vuelve a editar anotaciones y cambia el orden de capas
- **OCR**: reconocimiento offline de texto y tablas (opcional)
- **Captura larga**: desplazamiento automático y unión sobre la marcha
- **Grabar**: graba cualquier zona en MP4, WMV o GIF
- **Limpio**: gratis, código abierto, sin anuncios ni telemetría
- **Multilingüe**: 8 idiomas incluidos; sigue a Windows por defecto

> [!IMPORTANT]
> Muchas interacciones de este proyecto están tomadas de Snipaste: su manejo es sencillamente demasiado bueno. Mis respetos al desarrollador de Snipaste.

## Descargar

Descarga el instalador o la versión portable en [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

- **Instalador estándar**: `sniplite_win_setup_amd64.exe`
- **Portable**: `sniplite_<versión>_portable_x64.exe`
- **Portable con OCR**: `sniplite_<versión>_portable_with_OCR_x64.exe`

Una vez instalado, el ejecutable es idéntico al de la versión portable: sniplite solo comprueba si existe el archivo marcador `sniplite.com` para distinguirlos.

Las actualizaciones, el inicio con Windows y la descarga de OCR desde la app están desactivados en la versión portable para evitar fallos raros. Si los necesitas, configúralos a mano.

## Compatibilidad

- **Sistema**: Windows 10 2004+
- **Arquitectura**: solo x86-64 (amd64)
- **Pantalla**: varios monitores, escalado DPI mixto y HDR
- **Dependencias**: cero runtimes adicionales
- **Limitaciones**: graba un monitor a la vez; no graba contenido protegido por DRM

## Atajos básicos

| Tecla | Acción |
| --- | --- |
| `F1` | Capturar |
| `F3` | Fijar (imagen o texto del portapapeles) |
| `Shift+F3` | Ocultar / mostrar todo lo fijado |
| `F4` | Capturar y OCR (requiere módulo OCR) |
| `Enter` | Copiar |
| `Ctrl+S` | Guardar |
| `Ctrl+T` / `Clic central` | Fijar directamente |
| `Ctrl+L` | Captura larga |
| 工具栏 | 将所选区域录制为 MP4 / WMV / GIF |
| `Esc` | Cancelar |

Clic derecho en el icono de la bandeja → **Ajustes** para ver más atajos y opciones. Casi todos son personalizables.

<img src="../pics/ui/en.png" alt="Ajustes de sniplite" width="66%">

## Línea de comandos

Funciona en terminal o scripts tanto en la versión instalada como en la portable. Ejecuta `sniplite help` para ver la ayuda.

| Comando | Acción |
| --- | --- |
| `sniplite capture` | Captura interactiva (como `F1`) |
| `sniplite capture --full --out a.png` | Pantalla completa sin interfaz a archivo |
| `sniplite capture --rect 0,0,800,600` | Zona sin interfaz al portapapeles |
| `sniplite capture --wait --once` | Espera a terminar; sale después si no estaba abierto |
| `sniplite pin [imagen]` | Fija una imagen (o el portapapeles) |
| `sniplite pick` | Abre el cuentagotas |
| `sniplite ocr [--copy]` | OCR en zona (`--copy` copia al instante) |
| `sniplite settings [página]` | Abre Ajustes (`ocr`, `hotkeys`, `record`, etc.) |
| `sniplite update [--install]` | Busca actualizaciones (`--install` instala) |
| `sniplite status` / `quit` / `version` | Estado / salir / versión |

<sub>La línea de comandos seguirá mejorando en próximas versiones.</sub>

- **Salidas combinadas**: `capture` combina `--out <archivo|carpeta>`, `--clip` y `--pin`
- **Ideal para scripts**: salida `--json` y códigos de salida estándar (`0` ok, `6` cancelado, etc.)
- **Cambio temporal**: `sniplite start --gdi` usa menos RAM; `--dxgi` vuelve al modo rápido

## Comparativa

| Herramienta | Descarga | RAM en reposo | Atajo → listo |
| --- | --- | --- | --- |
| **sniplite** | 0,4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | N/D |
| ShareX 22.4.0 | 139 MB | 58 MB | N/D |

<sub>Prueba orientativa, solo como referencia.</sub>

## Compilar

Instala [w64devkit](https://github.com/skeeto/w64devkit) (o MinGW-w64) y [NSIS 3 Unicode](https://nsis.sourceforge.io/), añádelos al `PATH` y ejecuta `build.bat`.

## Licencia

Código abierto bajo licencia [MIT](../LICENSE).

El ejecutable principal solo usa bibliotecas del sistema de Windows. El módulo OCR offline opcional incluye:

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) (MIT) y el [runtime de VC++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)
- Modelos PP-OCRv6 de [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) (Apache 2.0), convertidos a ONNX por [RapidOCR](https://github.com/RapidAI/RapidOCR)
