<div align="center">

<img src="../pics/icon.png" width="96" alt="icône de sniplite">

# sniplite

**Capture d'écran et épinglage, ultra-léger et rapide**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-1677e5?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![version](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=version&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![système](https://img.shields.io/badge/syst%C3%A8me-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#télécharger) [![licence](https://img.shields.io/badge/licence-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Classement hebdomadaire Assembly" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Classement quotidien Assembly" width="250" height="55"></a>

[**Télécharger**](#télécharger) | [Raccourcis de base](#raccourcis-de-base) | [Performances](#performances)

<img src="../pics/demo-edit.png" alt="Sélectionnez une zone et dessinez-y directement des cercles, des flèches, du texte et des numéros" width="66%">
<br>
<img src="../pics/demo-select.png" alt="Avant la capture, la fenêtre ou le contrôle sous la souris est repéré pour vous ; la loupe montre les pixels et les couleurs" width="32.5%"> <img src="../pics/demo-pin.png" alt="Épinglez une capture ou du texte à l'écran ; la molette zoome" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="Lire le texte de la sélection ; un tableau garde ses colonnes" width="66%">
<br>
<img src="../pics/demo-long.png" alt="Faites défiler une page : elle devient une seule longue capture" width="66%">

</div>

## Points forts

- **Rapide** : taillé pour les CPU x86_64 et Windows modernes, en exploitant tout leur potentiel
- **Léger** : objectif permanent sous les 500 Kio, sans aucun runtime externe
- **Épinglage** : épingle captures et textes au premier plan, zoom à la molette
- **Annotation** : flèches, formes, texte, mosaïque, projecteur, loupe, pipette
- **Édition** : modifiez vos annotations après coup et ajustez l'ordre des calques
- **OCR** : reconnaissance hors ligne de texte et tableaux (en option)
- **Capture longue** : défilement auto et assemblage en direct
- **Enregistrement** : capture vidéo de zone en MP4, WMV et GIF
- **Propre** : gratuit, open source, sans pub ni télémétrie
- **Multilingue** : 8 langues intégrées, suit Windows par défaut

> [!IMPORTANT]
> Une grande partie des interactions de ce projet s'inspire de Snipaste — son ergonomie est tout simplement trop bien pensée. Chapeau au développeur de Snipaste.

## Télécharger

Récupérez l'installeur ou la version portable sur [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

- **Installeur standard** : `sniplite_win_setup_amd64.exe`
- **Portable** : `sniplite_<version>_portable_x64.exe`
- **Portable avec OCR** : `sniplite_<version>_portable_with_OCR_x64.exe`

Une fois installé, l'exécutable est strictement identique à la version portable : sniplite détecte simplement l'installation grâce à la présence du fichier marqueur `sniplite.com`.

Mises à jour, lancement au démarrage et téléchargement intégré de l'OCR sont désactivés en version portable pour éviter les bugs bizarres. Vous pouvez toujours les configurer à la main.

## Compatibilité

- **Système** : Windows 10 2004+
- **Architecture** : x86-64 (amd64) uniquement
- **Affichage** : multi-écrans, DPI mixte et HDR
- **Dépendances** : zéro runtime supplémentaire
- **Limites** : enregistrement sur un écran à la fois ; pas de capture des contenus protégés par DRM

## Raccourcis de base

| Touche | Action |
| --- | --- |
| `F1` | Capturer |
| `F3` | Épingler (image ou texte du presse-papiers) |
| `Shift+F3` | Masquer / afficher toutes les épingles |
| `F4` | Capturer et lancer l'OCR (module OCR requis) |
| `Enter` | Copier |
| `Ctrl+S` | Enregistrer |
| `Ctrl+T` / `Clic central` | Épingler directement |
| `Ctrl+L` | Capture longue |
| 工具栏 | 将所选区域录制为 MP4 / WMV / GIF |
| `Esc` | Annuler |

Clic droit sur l'icône de la barre d'état → **Préférences** pour tous les raccourcis et options. Presque tout est modifiable.

<img src="../pics/ui/en.png" alt="Préférences de sniplite" width="66%">

## Ligne de commande

Fonctionne depuis un terminal ou un script, en version installée comme portable. `sniplite help` affiche l'aide.

| Commande | Action |
| --- | --- |
| `sniplite capture` | Capture interactive (comme `F1`) |
| `sniplite capture --full --out a.png` | Plein écran silencieux vers un fichier |
| `sniplite capture --rect 0,0,800,600` | Zone silencieuse dans le presse-papiers |
| `sniplite capture --wait --once` | Attend la fin ; quitte ensuite s'il ne tournait pas |
| `sniplite pin [image]` | Épingle une image (ou le presse-papiers) |
| `sniplite pick` | Ouvre la pipette |
| `sniplite ocr [--copy]` | OCR sur zone (`--copy` copie aussitôt) |
| `sniplite settings [page]` | Ouvre les Préférences (`ocr`, `hotkeys`, `record`…) |
| `sniplite update [--install]` | Vérifie les mises à jour (`--install` installe) |
| `sniplite status` / `quit` / `version` | État / quitter / version |

<sub>La ligne de commande continuera de s'étoffer dans les prochaines versions.</sub>

- **Sorties combinées** : `capture` associe `--out <fichier|dossier>`, `--clip` et `--pin`
- **Taillé pour les scripts** : sortie `--json` et codes de retour standard (`0` ok, `6` annulé…)
- **Bascule ponctuelle** : `sniplite start --gdi` pour économiser la RAM ; `--dxgi` pour revenir au mode rapide

## Performances

| Outil | Téléchargement | Mémoire au repos | Raccourci → prêt |
| --- | --- | --- | --- |
| **sniplite** | 0,4 Mo | 11 Mo | 12 ms |
| Snipaste 2.11.3 | 19 Mo | 50 Mo | 121 ms |
| PixPin 3.6.6 | 66 Mo | 31 Mo | 142 ms |
| Greenshot 1.3.328 | 4 Mo | 16 Mo | 252 ms |
| Flameshot 15.0.0 | 18 Mo | 6 Mo | N/D |
| ShareX 22.4.0 | 139 Mo | 58 Mo | N/D |

<sub>Test rapide, donné à titre indicatif.</sub>

## Compilation

Installez [w64devkit](https://github.com/skeeto/w64devkit) (ou MinGW-w64) et [NSIS 3 Unicode](https://nsis.sourceforge.io/), ajoutez-les au `PATH` et lancez `build.bat`.

## Licence

Open source sous licence [MIT](../LICENSE).

Le binaire principal ne dépend que des bibliothèques système Windows. Le module OCR hors ligne optionnel inclut :

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) (MIT) et le [runtime VC++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)
- Modèles PP-OCRv6 de [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) (Apache 2.0), convertis en ONNX via [RapidOCR](https://github.com/RapidAI/RapidOCR)
