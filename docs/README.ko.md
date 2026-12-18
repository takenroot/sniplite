<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite 아이콘">

# sniplite

**초경량·초고속 스크린샷 & 핀 고정 도구**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-1677e5?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![버전](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%EB%B2%84%EC%A0%84&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![시스템](https://img.shields.io/badge/%EC%8B%9C%EC%8A%A4%ED%85%9C-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#다운로드) [![라이선스](https://img.shields.io/badge/%EB%9D%BC%EC%9D%B4%EC%84%A0%EC%8A%A4-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly 주간 순위" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly 일간 순위" width="250" height="55"></a>

[**다운로드**](#다운로드) | [기본 단축키](#기본-단축키) | [성능 비교](#성능-비교)

<img src="../pics/demo-edit.png" alt="영역을 선택하고 그 위에 바로 원, 화살표, 텍스트, 번호를 그립니다" width="66%">
<br>
<img src="../pics/demo-select.png" alt="캡처 전에 마우스 아래의 창과 컨트롤을 자동으로 찾아 주고, 돋보기로 픽셀과 색을 확인할 수 있습니다" width="32.5%"> <img src="../pics/demo-pin.png" alt="스크린샷이나 텍스트를 모든 창 위에 고정하고 휠로 확대/축소합니다" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="선택한 영역의 글자를 읽습니다. 표는 열을 유지합니다" width="66%">
<br>
<img src="../pics/demo-long.png" alt="페이지를 스크롤하면 하나의 긴 스크린샷으로 이어집니다" width="66%">

</div>

## 특징

- **빠름**: 최신 x86_64와 최신 Windows 기능을 최대한 활용해 최적화
- **가벼움**: 본체 500 KiB 미만 유지가 목표, 추가 런타임 불필요
- **핀 고정**: 캡처나 텍스트를 항상 위에 고정, 휠로 확대/축소
- **주석**: 화살표, 도형, 텍스트, 모자이크, 스포트라이트, 돋보기, 스포이드
- **편집**: 그려 둔 주석 재편집 및 레이어 순서 조정
- **OCR**: 오프라인 텍스트·표 바로 인식 (선택)
- **긴 캡처**: 자동 스크롤하며 실시간으로 이어 붙이기
- **녹화**: 원하는 영역을 MP4, WMV, GIF로 녹화
- **깔끔함**: 무료 오픈소스, 광고 없음, 데이터 수집 없음
- **다국어**: 8개 언어 내장, 기본값은 시스템 언어 따름

> [!IMPORTANT]
> 이 프로젝트의 많은 인터랙션은 Snipaste에서 영감을 받았습니다. 너무나 완벽한 사용성이라 Snipaste 개발자분께 깊은 경의를 표합니다.

## 다운로드

[Releases](https://github.com/MrTangLuyao/sniplite/releases/latest)에서 설치형 또는 포터블 버전을 받으세요.

- **표준 설치형**: `sniplite_win_setup_amd64.exe`
- **포터블**: `sniplite_<버전>_portable_x64.exe`
- **OCR 포함 포터블**: `sniplite_<버전>_portable_with_OCR_x64.exe`

설치 후 프로그램 파일은 포터블 버전과 완전히 같으며, 별 의미 없는 `sniplite.com` 파일이 있는지 여부로만 설치 버전을 구분합니다.

포터블 버전은 애매한 오류를 피하려고 업데이트, 시작 프로그램 등록, 앱 내 OCR 다운로드를 막아 두었습니다. 필요하면 직접 설정해 주세요.

## 호환성

- **OS**: Windows 10 2004+
- **아키텍처**: x86-64 (amd64) 전용
- **디스플레이**: 다중 모니터, 혼합 DPI 배율, HDR 화면 지원
- **의존성**: 추가 런타임 불필요
- **제한**: 녹화는 한 번에 모니터 1대만 지원, DRM 보호 콘텐츠 녹화 불가

## 기본 단축키

| 키 | 동작 |
| --- | --- |
| `F1` | 캡처 시작 |
| `F3` | 핀 고정 (클립보드 이미지·텍스트) |
| `Shift+F3` | 모든 핀 숨기기 / 표시 |
| `F4` | 캡처 후 OCR (OCR 모듈 필요) |
| `Enter` | 복사 |
| `Ctrl+S` | 저장 |
| `Ctrl+T` / `가운데 클릭` | 바로 핀 고정 |
| `Ctrl+L` | 긴 캡처 |
| 工具栏 | 将所选区域录制为 MP4 / WMV / GIF |
| `Esc` | 취소 |

더 많은 단축키와 옵션은 트레이 우클릭 → **설정**에서 볼 수 있으며 대부분 바꿀 수 있습니다.

<img src="../pics/ui/en.png" alt="sniplite 설정" width="66%">

## 명령줄

설치형·포터블 모두 터미널이나 스크립트에서 쓸 수 있습니다. `sniplite help`로 도움말을 확인하세요.

| 명령 | 동작 |
| --- | --- |
| `sniplite capture` | 대화형 캡처 (`F1`과 동일) |
| `sniplite capture --full --out a.png` | UI 없이 전체 화면 저장 |
| `sniplite capture --rect 0,0,800,600` | UI 없이 지정 영역 복사 |
| `sniplite capture --wait --once` | 끝날 때까지 대기, 미실행 상태였다면 그대로 종료 |
| `sniplite pin [이미지]` | 이미지 고정 (생략 시 클립보드) |
| `sniplite pick` | 스포이드 열기 |
| `sniplite ocr [--copy]` | 영역 선택 후 OCR (`--copy`로 바로 복사) |
| `sniplite settings [페이지]` | 설정 열기 (`ocr`, `hotkeys`, `record` 등 지정 가능) |
| `sniplite update [--install]` | 업데이트 확인 (`--install`로 자동 설치) |
| `sniplite status` / `quit` / `version` | 상태 / 종료 / 버전 |

<sub>명령줄 기능은 앞으로의 버전에서 계속 보완될 예정입니다.</sub>

- **출력 조합**: `capture`에서 `--out <파일|폴더>`, `--clip`, `--pin` 동시 사용 가능
- **스크립트 친화**: `--json` 출력 및 표준 종료 코드 (`0` 성공, `6` 취소 등) 지원
- **임시 전환**: `sniplite start --gdi`로 메모리 절약 모드, `--dxgi`로 고속 모드 복귀

## 성능 비교

| 도구 | 다운로드 크기 | 유휴 메모리 | 단축키 → 준비 |
| --- | --- | --- | --- |
| **sniplite** | 0.4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | 미측정 |
| ShareX 22.4.0 | 139 MB | 58 MB | 미측정 |

<sub>간단 테스트 결과이며 참고용입니다.</sub>

## 빌드

[w64devkit](https://github.com/skeeto/w64devkit)(또는 MinGW-w64)과 [NSIS 3 Unicode](https://nsis.sourceforge.io/)를 `PATH`에 추가한 뒤 `build.bat`을 실행하면 됩니다.

## 라이선스

[MIT](../LICENSE) 라이선스로 공개되어 있습니다.

본체는 Windows 시스템 라이브러리만 사용합니다. 선택 설치하는 오프라인 OCR 모듈에는 다음 서드파티 구성 요소가 포함됩니다:

- [ONNX Runtime](https://github.com/microsoft/onnxruntime)(MIT) 및 [VC++ 런타임](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files)
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) PP-OCRv6 모델(Apache 2.0), ONNX 변환은 [RapidOCR](https://github.com/RapidAI/RapidOCR) 출처
