# AMON USB Audio Driver

Infrasonic **AMON**(USB `1A4E:7021`)을 최신 macOS(Apple Silicon, macOS 27)에서 사용하기 위한 사용자 공간 드라이버와 control panel입니다.

## 구성

| 경로 | 설명 |
| --- | --- |
| `src/hal/AmonHAL.cpp` | CoreAudio AudioServerPlugIn (HAL 드라이버). USB 등시성 오디오 입출력과 제어 채널을 담당 |
| `src/usb/` | IOUSBLib 기반 USB 장치·등시성 스트리밍 래퍼 |
| `src/control/` | AMON 코덱 레지스터 bit-bang 인코더와 공유 상태 구조체 |
| `panel/` | SwiftUI control panel (`AmonPanel.app`) |
| `tools/` | 역공학·검증용 CLI (디스크립터, 제어, 캡처, 출력, HAL 호스트 테스트) |
| `docs/reverse-engineering/` | 원본 kext/패널/드라이버 분석 기록 |
| `docs/quality-assurance/` | 검증 결과와 알려진 제한 |

## 동작 방식

- 원본 kext는 vendor-specific 인터페이스에 UAC1 스타일의 샘플레이트 제어와 자체 등시성 포맷을 사용합니다.
- 오디오는 CoreAudio HAL 플러그인이 직접 IOUSBLib로 등시성 전송을 수행합니다. kext나 DriverKit dext가 필요 없습니다.
- 하드웨어 제어(입력 선택, 모니터)는 코덱 레지스터를 bit-bang하는 9바이트 bulk 패킷으로 전달합니다.
- 패널과 드라이버는 `/tmp/com.amon.hal.state`(제어)와 `/tmp/com.amon.hal.levels`(레벨) 파일로 통신합니다. CoreAudio의 표준 볼륨/뮤트 속성이 이 환경에서 노출되지 않아 택한 방식입니다.

## 빌드

```sh
make                 # build/AmonHAL.driver
cd panel && xcodegen generate
xcodebuild -project AmonPanel.xcodeproj -scheme AmonPanel -configuration Release \
  -derivedDataPath ../build/panel-derived SYMROOT=../build/panel build
```

## 설치

```sh
sudo scripts/install.sh       # HAL 드라이버 설치 + coreaudiod 재시작
open build/panel/Release/AmonPanel.app
```

설치 스크립트는 `/Library/Audio/Plug-Ins/HAL/AmonHAL.driver`를 복사하고 `coreaudiod`를 재시작합니다. 드라이버는 Developer ID로 서명되어 있어야 하며, 로컬 빌드는 `codesign`으로 서명합니다.

## 사용

1. `AmonPanel`을 실행합니다.
2. 시스템 설정 > 사운드 또는 Audio MIDI Setup에서 **Infrasonic AMON**을 선택합니다.
3. 패널에서 LINE/MIC, 입력 뮤트, 출력 볼륨/뮤트, 모니터를 조절합니다.
4. 레벨 미터는 입력/출력 피크를 표시합니다.

## 지원 상태

- 48kHz/2ch/24-bit 입출력 실기 검증 완료
- 44.1/48/88.2/96kHz 노출 (48kHz 외 레이트는 미검증)
- 입력 선택·모니터는 하드웨어 레지스터, 출력 볼륨·뮤트는 HAL 소프트웨어 게인
- MIDI 입출력은 미구현
- 표준 macOS 볼륨/뮤트 속성은 노출되지 않음 (패널 사용)

자세한 프로토콜과 검증 결과는 `docs/`를 참고하세요.
