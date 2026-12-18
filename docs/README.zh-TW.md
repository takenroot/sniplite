<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite 圖示">

# sniplite

**極度輕量快速的截圖貼圖工具**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-1677e5?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![版本](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%E7%89%88%E6%9C%AC&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![系統](https://img.shields.io/badge/%E7%B3%BB%E7%B5%B1-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#下載) [![授權](https://img.shields.io/badge/%E6%8E%88%E6%AC%8A-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly 週榜" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly 日榜" width="250" height="55"></a>

[**下載**](#下載) | [基本快速鍵](#基本快速鍵) | [效能比較](#效能比較)

<img src="../pics/zh/demo-edit.png" alt="框選一塊區域，直接在上面畫圈、箭頭、文字和序號" width="66%">
<br>
<img src="../pics/zh/demo-select.png" alt="截圖前自動辨識滑鼠下的視窗和控制項，放大鏡能看清像素和顏色" width="32.5%"> <img src="../pics/zh/demo-pin.png" alt="把截圖或文字釘在螢幕最上層，滾輪縮放" width="32.5%">
<br>
<img src="../pics/zh/demo-ocr.png" alt="辨識選取範圍裡的文字，表格保持分欄" width="66%">
<br>
<img src="../pics/zh/demo-long.png" alt="捲動頁面，自動拼成一張長截圖" width="66%">

</div>

## 特色

- **快**：專為現代 x86_64 架構與現代 Windows 最佳化，充分發揮硬體與系統特性
- **輕**：始終以本體低於 500 KiB 為目標，不需額外執行環境
- **貼圖**：支援將截圖與文字釘在螢幕最上層，滾輪直接縮放
- **標註**：箭頭、圖形、文字、馬賽克、聚光燈、放大鏡、取色
- **編輯**：支援修改已加上的標註與調整圖層順序
- **識字**：支援離線 OCR，文字與表格直接辨識（選用）
- **長圖**：自動捲動頁面，邊捲邊拼接
- **錄影**：支援區域錄製 MP4、WMV 與 GIF
- **純淨**：開源免費，無廣告，不收集任何資料
- **多語言**：內建 8 種語言，預設跟隨系統

> [!IMPORTANT]
> 本專案的許多互動設計借鑑了 Snipaste，它的互動邏輯實在太完美了，特此向 Snipaste 開發者致敬。

## 下載

前往 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 下載安裝版或可攜版。

- **標準安裝版**：`sniplite_win_setup_amd64.exe`
- **可攜版**：`sniplite_<版本>_portable_x64.exe`
- **含 OCR 功能的可攜版**：`sniplite_<版本>_portable_with_OCR_x64.exe`

安裝版安裝後的程式檔案與可攜版完全相同，僅透過檢查是否存在無實際用途的 `sniplite.com` 來判斷是否為安裝版。

為避免出現莫名其妙的問題，可攜版停用了更新、開機自動啟動與 OCR 手動下載功能；有需要可自行手動設定。

## 相容性

- **系統**：Windows 10 2004+
- **架構**：僅支援 x86-64 (amd64)
- **顯示**：支援多螢幕、不同縮放比例高分屏（DPI）與 HDR 螢幕
- **相依性**：無需額外執行環境
- **限制**：錄影一次僅支援單一顯示器，不提供版權保護（DRM）內容錄製

## 基本快速鍵

| 按鍵 | 作用 |
| --- | --- |
| `F1` | 開始截圖 |
| `F3` | 貼圖（剪貼簿圖片或文字） |
| `Shift+F3` | 隱藏 / 顯示所有貼圖 |
| `F4` | 截圖並辨識文字（需 OCR 模組） |
| `Enter` | 複製截圖 |
| `Ctrl+S` | 儲存截圖 |
| `Ctrl+T` / `滑鼠中鍵` | 直接貼圖 |
| `Ctrl+L` | 長截圖 |
| 工具栏 | 将所选区域录制为 MP4 / WMV / GIF |
| `Esc` | 取消 |

更多快速鍵與選項可在系統匣右鍵 **偏好設定** 中查看，大部分快速鍵都可自訂。

<img src="../pics/ui/zh-CN.png" alt="sniplite 偏好設定" width="66%">

## 命令列

支援在終端機或腳本中呼叫，安裝版與可攜版通用，執行 `sniplite help` 可查看說明。

| 指令 | 作用 |
| --- | --- |
| `sniplite capture` | 互動截圖（同 `F1`） |
| `sniplite capture --full --out a.png` | 無介面截全螢幕並儲存 |
| `sniplite capture --rect 0,0,800,600` | 無介面截指定區域到剪貼簿 |
| `sniplite capture --wait --once` | 等待截完返回；未執行時截完即結束 |
| `sniplite pin [圖片]` | 貼圖（省略路徑則貼剪貼簿） |
| `sniplite pick` | 開啟取色器 |
| `sniplite ocr [--copy]` | 框選識字（`--copy` 直接複製） |
| `sniplite settings [頁面]` | 開啟偏好設定（可指定 `ocr`、`hotkeys`、`record` 等頁） |
| `sniplite update [--install]` | 檢查更新（`--install` 自動安裝） |
| `sniplite status` / `quit` / `version` | 查看狀態 / 結束 / 版本號 |

<sub>命令列操作將於未來版本持續完善。</sub>

- **組合輸出**：`capture` 可同時搭配 `--out 檔案或資料夾`、`--clip`（複製）、`--pin`（貼圖）
- **腳本友善**：支援 `--json` 輸出，附帶標準結束代碼（`0` 成功、`6` 取消等）
- **臨時切換**：`sniplite start --gdi` 走省記憶體擷取，`--dxgi` 切回高速模式

## 效能比較

| 軟體 | 下載大小 | 閒置記憶體 | 按下熱鍵到就緒 |
| --- | --- | --- | --- |
| **sniplite** | 0.4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | 未測得 |
| ShareX 22.4.0 | 139 MB | 58 MB | 未測得 |

<sub>非嚴謹測試，僅供參考。</sub>

## 編譯

安裝 [w64devkit](https://github.com/skeeto/w64devkit)（或 MinGW-w64）與 [NSIS 3 Unicode](https://nsis.sourceforge.io/)，加入 `PATH` 後執行 `build.bat` 即可。

## 授權

本專案基於 [MIT](../LICENSE) 授權條款開源。

本體僅相依於 Windows 系統函式庫。選用的離線 OCR 模組包含以下第三方元件：

- [ONNX Runtime](https://github.com/microsoft/onnxruntime)（MIT）及 [VC++ 執行階段](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) PP-OCRv6 模型（Apache 2.0），ONNX 轉換自 [RapidOCR](https://github.com/RapidAI/RapidOCR)
