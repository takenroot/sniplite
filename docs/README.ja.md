<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite のアイコン">

# sniplite

**超軽量・高速なスクリーンショット＆ピン留めツール**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-1677e5?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![バージョン](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%E3%83%90%E3%83%BC%E3%82%B8%E3%83%A7%E3%83%B3&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![対応 OS](https://img.shields.io/badge/%E5%AF%BE%E5%BF%9C%20OS-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#ダウンロード) [![ライセンス](https://img.shields.io/badge/%E3%83%A9%E3%82%A4%E3%82%BB%E3%83%B3%E3%82%B9-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly 週間ランキング" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly 日間ランキング" width="250" height="55"></a>

[**ダウンロード**](#ダウンロード) | [基本ショートカット](#基本ショートカット) | [パフォーマンス比較](#パフォーマンス比較)

<img src="../pics/demo-edit.png" alt="範囲を選んで、その上に丸、矢印、文字、番号を直接描けます" width="66%">
<br>
<img src="../pics/demo-select.png" alt="キャプチャ前にマウスの下のウィンドウやコントロールを自動で検出。拡大鏡でピクセルと色を確認できます" width="32.5%"> <img src="../pics/demo-pin.png" alt="スクリーンショットや文字を画面の最前面にピン留め。ホイールで拡大縮小" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="選択範囲の文字を読み取ります。表は列を保ちます" width="66%">
<br>
<img src="../pics/demo-long.png" alt="ページをスクロールすると 1 枚の長いスクリーンショットになります" width="66%">

</div>

## 特長

- **高速**：モダンな x86_64 と Windows に特化して最適化
- **軽量**：本体 500 KiB 未満を常に目標とし、追加ランタイム不要
- **ピン留め**：画像やテキストを最前面に固定、ホイールで拡大縮小
- **注釈**：矢印、図形、テキスト、モザイク、スポットライト、拡大鏡、スポイト
- **再編集**：描いた注釈の編集やレイヤー順の調整に対応
- **OCR**：オフラインで文字・表をそのまま認識（任意）
- **長尺キャプチャ**：自動スクロールしながらリアルタイムに結合
- **録画**：指定範囲を MP4 / WMV / GIF で録画
- **クリーン**：無料・オープンソース、広告なし、データ収集なし
- **多言語**：8 言語内蔵、既定では Windows に追従

> [!IMPORTANT]
> 本プロジェクトの操作感の多くは Snipaste を参考にしています。あの完成された操作設計は本当に見事です。Snipaste の開発者に敬意を表します。

## ダウンロード

[Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) からインストーラー版またはポータブル版を入手してください。

- **標準インストーラー版**：`sniplite_win_setup_amd64.exe`
- **ポータブル版**：`sniplite_<バージョン>_portable_x64.exe`
- **OCR 同梱ポータブル版**：`sniplite_<バージョン>_portable_with_OCR_x64.exe`

インストール後の本体ファイルはポータブル版とまったく同じで、目印代わりの `sniplite.com` の有無だけでインストール版かどうかを判定しています。

原因不明のトラブルを避けるため、ポータブル版では更新・スタートアップ起動・アプリ内からの OCR ダウンロードを無効にしています。必要な場合は手動で設定してください。

## 動作環境

- **OS**：Windows 10 2004+
- **アーキテクチャ**：x86-64 (amd64) 専用
- **ディスプレイ**：マルチモニター、混在 DPI、HDR 対応
- **依存**：追加ランタイム不要
- **制限**：録画は一度に 1 画面のみ。DRM 保護コンテンツの録画には非対応

## 基本ショートカット

| キー | 操作 |
| --- | --- |
| `F1` | キャプチャ開始 |
| `F3` | ピン留め（クリップボードの画像・文字） |
| `Shift+F3` | ピンをすべて隠す / 表示 |
| `F4` | キャプチャして OCR（要 OCR モジュール） |
| `Enter` | コピー |
| `Ctrl+S` | 保存 |
| `Ctrl+T` / `中クリック` | 直接ピン留め |
| `Ctrl+L` | 長尺キャプチャ |
| 工具栏 | 将所选区域录制为 MP4 / WMV / GIF |
| `Esc` | キャンセル |

その他のショートカットや設定は、トレイ右クリック → **設定** から確認できます。ほとんど変更可能です。

<img src="../pics/ui/en.png" alt="sniplite 設定" width="66%">

## コマンドライン

インストール版・ポータブル版ともにターミナルやスクリプトから実行可能。`sniplite help` でヘルプを表示します。

| コマンド | 操作 |
| --- | --- |
| `sniplite capture` | 対話キャプチャ（`F1` と同じ） |
| `sniplite capture --full --out a.png` | UI なしで全画面を保存 |
| `sniplite capture --rect 0,0,800,600` | UI なしで指定範囲をコピー |
| `sniplite capture --wait --once` | 完了まで待機、未起動ならそのまま終了 |
| `sniplite pin [画像]` | 画像をピン留め（省略時はクリップボード） |
| `sniplite pick` | スポイトを開く |
| `sniplite ocr [--copy]` | 範囲選択して OCR（`--copy` で即コピー） |
| `sniplite settings [ページ]` | 設定を開く（`ocr`、`hotkeys`、`record` など指定可） |
| `sniplite update [--install]` | 更新確認（`--install` で自動インストール） |
| `sniplite status` / `quit` / `version` | 状態 / 終了 / バージョン |

<sub>コマンドライン機能は今後のバージョンでさらに拡充予定です。</sub>

- **出力の組み合わせ**：`capture` は `--out <ファイル|フォルダー>`、`--clip`、`--pin` を併用可
- **スクリプト向け**：`--json` 出力と標準終了コード（`0` 成功、`6` キャンセルなど）に対応
- **一時切り替え**：`sniplite start --gdi` で省メモリ取得、`--dxgi` で高速モードに復帰

## パフォーマンス比較

| ツール | ダウンロードサイズ | アイドル時メモリ | ホットキーから起動まで |
| --- | --- | --- | --- |
| **sniplite** | 0.4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | 未計測 |
| ShareX 22.4.0 | 139 MB | 58 MB | 未計測 |

<sub>簡易計測のため参考値です。</sub>

## ビルド

[w64devkit](https://github.com/skeeto/w64devkit)（または MinGW-w64）と [NSIS 3 Unicode](https://nsis.sourceforge.io/) を `PATH` に通して `build.bat` を実行するだけです。

## ライセンス

[MIT](../LICENSE) ライセンスで公開しています。

本体は Windows 標準ライブラリのみに依存。任意のオフライン OCR モジュールには以下のサードパーティ製コンポーネントが含まれます：

- [ONNX Runtime](https://github.com/microsoft/onnxruntime)（MIT）および [VC++ ランタイム](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) PP-OCRv6 モデル（Apache 2.0）、ONNX 変換は [RapidOCR](https://github.com/RapidAI/RapidOCR) より
