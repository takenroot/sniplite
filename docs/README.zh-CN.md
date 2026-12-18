<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite 图标">

# sniplite

**极度轻量快速的截图贴图工具**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-1677e5?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![版本](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%E7%89%88%E6%9C%AC&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![系统](https://img.shields.io/badge/%E7%B3%BB%E7%BB%9F-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#下载) [![许可证](https://img.shields.io/badge/%E8%AE%B8%E5%8F%AF%E8%AF%81-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly 周榜" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly 日榜" width="250" height="55"></a>

[**下载**](#下载) | [默认快捷键](#默认快捷键) | [性能对比](#性能对比)

<img src="../pics/zh/demo-edit.png" alt="框选一块区域，直接在上面画圈、箭头、文字和序号" width="66%">
<br>
<img src="../pics/zh/demo-select.png" alt="截图前自动识别鼠标下的窗口和控件，放大镜能看清像素和颜色" width="32.5%"> <img src="../pics/zh/demo-pin.png" alt="把截图或文字钉在屏幕最上层，滚轮缩放" width="32.5%">
<br>
<img src="../pics/zh/demo-ocr.png" alt="识别选区里的文字，表格保持分列" width="66%">
<br>
<img src="../pics/zh/demo-long.png" alt="滚动页面，自动拼成一张长截图" width="66%">

</div>

## 特色

- **快**：专为现代 x86_64 架构 与 现代Windows 优化 充分利用其特性
- **轻**：始终以本体低于 500Kib 为目标，无需额外运行库
- **贴图**：支持截图和文字可钉在屏幕最上层及滚轮缩放
- **标注**：箭头、图形、文字、马赛克、聚光灯、放大镜、取色
- **编辑**：支持修改编辑已添加的批注与调整层级
- **识字**：支持离线 OCR，文字与表格直接识别（可选）
- **长图**：自动滚动页面，边滚边拼接
- **录屏**：支持区域录制 MP4、WMV 和 GIF
- **纯净**：开源免费，无广告，不收集任何数据
- **多语言**：内置 8 种语言，默认跟随系统

> [!IMPORTANT]
> 本项目的很多交互借鉴了 Snipaste 这款软件，其交互逻辑过于完美，向 Snipaste 开发者表示致敬。



## 下载

前往 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 下载安装版或便携版。

- **标准安装版**：`sniplite_win_setup_amd64.exe`
- **便携版**：`sniplite_<版本>_portable_x64.exe`
- **含 OCR 功能的便携版**：`sniplite_<版本>_portable_with_OCR_x64.exe`



安装版在安装后与便携版软件的程序文件是完全相同的，通过检测是否存在无意义的sniplite.com 文件来判断是否为安装版。

便携版无法使用 更新，开机自启 与 OCR 手动下载功能防止出现玄学问题。有需求的可以手动设置。



## 兼容性

- **系统**：Windows 10 2004+
- **架构**：仅支持 x86-64 (amd64)
- **显示**：支持多屏 不同缩放比高分屏（DPI）与 HDR 屏幕
- **依赖**：无需额外运行库
- **限制**：录屏一次仅支持单个显示器 不提供版权保护（DRM）内容录制。



## 基本快捷键

| 按键 | 作用 |
| --- | --- |
| `F1` | 开始截图 |
| `F3` | 贴图（剪贴板图片或文字） |
| `Shift+F3` | 隐藏 / 显示所有贴图 |
| `F4` | 截图并识别文字（需 OCR 模块） |
| `Enter` | 复制截图 |
| `Ctrl+S` | 保存截图 |
| `Ctrl+T` / `鼠标中键` | 直接贴图 |
| `Ctrl+L` | 长截图 |
| 工具栏 | 将所选区域录制为 MP4 / WMV / GIF |
| `Esc` | 取消 |

更多快捷键与选项可在托盘右键 **首选项** 中查看 大部分快捷键都可以修改

<img src="../pics/ui/zh-CN.png" alt="sniplite 首选项" width="66%">



## 命令行

支持在终端或脚本中调用 安装版与便携版通用，运行 `sniplite help` 可查看帮助

| 命令                                   | 作用                                                 |
| -------------------------------------- | ---------------------------------------------------- |
| `sniplite capture`                     | 交互截图（同 `F1`）                                  |
| `sniplite capture --full --out a.png`  | 无界面截全屏并保存                                   |
| `sniplite capture --rect 0,0,800,600`  | 无界面截指定区域到剪贴板                             |
| `sniplite capture --wait --once`       | 等待截完返回；未运行时截完即退出                     |
| `sniplite pin [图片]`                  | 贴图（省略路径则贴剪贴板）                           |
| `sniplite pick`                        | 打开取色器                                           |
| `sniplite ocr [--copy]`                | 框选识字（`--copy` 直接复制）                        |
| `sniplite settings [页面]`             | 打开首选项（可指定 `ocr`、`hotkeys`、`record` 等页） |
| `sniplite update [--install]`          | 检查更新（`--install` 自动安装）                     |
| `sniplite status` / `quit` / `version` | 查看状态 / 退出 / 版本号                             |

<sub>命令行操作将会在未来版本中完善</sub>

- **组合输出**：`capture` 可同时搭配 `--out 文件或目录`、`--clip`（复制）、`--pin`（贴图）
- **脚本友好**：支持 `--json` 输出，并带标准退出码（`0` 成功、`6` 取消等）
- **临时切换**：`sniplite start --gdi` 用省内存抓屏，`--dxgi` 切回高速模式



## 性能对比

| 软件 | 下载大小 | 空闲内存 | 按下热键到就绪 |
| --- | --- | --- | --- |
| **sniplite** | 0.4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | 未测得 |
| ShareX 22.4.0 | 139 MB | 58 MB | 未测得 |

<sub>非严谨测试，仅供参考。</sub>



## 编译

安装 [w64devkit](https://github.com/skeeto/w64devkit)（或 MinGW-w64）与 [NSIS 3 Unicode](https://nsis.sourceforge.io/)，加入 `PATH` 后运行 `build.bat` 即可。



## 许可证

本项目基于 [MIT](../LICENSE) 协议开源。

本体仅依赖 Windows 系统库。可选的离线 OCR 模块包含以下第三方组件：

- [ONNX Runtime](https://github.com/microsoft/onnxruntime)（MIT）及 [VC++ 运行库](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) PP-OCRv6 模型（Apache 2.0），ONNX 转换自 [RapidOCR](https://github.com/RapidAI/RapidOCR)
