# AMON USB Audio Driver

Infrasonic **AMON**(USB `1A4E:7021`)을 최신 macOS(Apple Silicon)에서 사용하기 위한 사용자 공간 드라이버와 control panel입니다. kext나 DriverKit 없이 CoreAudio HAL 플러그인이 IOUSBLib로 직접 등시성 오디오를 전송합니다.

## 기능

- 44.1/48/88.2/96kHz, 2ch, 24-bit 입출력
- 원본 패널 재현: LINE/MIC, INPUT/OUTPUT MUTE, L/R 볼륨, LINK, MONITOR, Restore Defaults, Always on Top
- 원본과 같은 `127..255` fader와 `(raw-255)*0.5` dB 표시
- 추가 기능: AUX 입력, 입력 게인, 입력/출력 레벨 미터, 샘플레이트 선택, MIDI
- 설정 저장 키: `KeyVolume0/1`, `keyMute0/1`, `keyLink`, `keyMonitor`, `keyInputSource`
- 입력 선택·모니터는 코덱 레지스터로 하드웨어 제어
- 출력 볼륨·뮤트·입력 게인은 HAL 소프트웨어 게인

## 요구 사항

- macOS 13 이상
- Developer ID Application 인증서 (HAL 플러그인 서명)
- 패널 빌드: Xcode command line tools, `xcodegen`

## 빌드

```sh
make          # build/AmonHAL.driver
make panel    # build/panel/Release/AmonPanel.app
```

## 설치

```sh
sudo scripts/install.sh
open ~/Applications/AmonPanel.app
```

`scripts/install.sh`가 HAL 드라이버를 Developer ID로 서명해 `/Library/Audio/Plug-Ins/HAL/`에 복사하고 `coreaudiod`를 재시작합니다. 패널은 `~/Applications/`에 복사됩니다.

## 사용

1. `AmonPanel`을 실행합니다.
2. 시스템 설정 > 사운드 또는 Audio MIDI Setup에서 **Infrasonic AMON**을 선택합니다.
3. LINE/MIC/AUX, 입력 뮤트/게인, L/R 볼륨, 출력 뮤트, 모니터, 링크를 조절합니다.
4. 필요하면 샘플레이트를 44.1/48/88.2/96kHz에서 선택합니다.
5. MIDI 앱에서는 `AMON MIDI In`으로 보내고 `AMON MIDI Out`에서 받습니다.

## 검증 상태

- 44.1/48/88.2/96kHz 입출력 실기 검증
- 입력 소스, 입력 뮤트/게인, 출력 볼륨/뮤트, 모니터, 링크 동작 확인
- MIDI out USB 패킷과 MIDI in → CoreMIDI 경로 확인
- 외부 MIDI 장비 왕복, 모니터 실제 청취, 88.2/96kHz 장시간 안정성은 미검증
- MIDI 포트는 패널이 실행 중일 때 제공
- 버퍼 크기는 호스트가 결정하며 패널은 표시만 함
- 출력 볼륨은 소프트웨어 게인이며 DAC는 0 dB로 초기화
- 표준 macOS 볼륨/뮤트 속성은 노출되지 않아 패널을 사용

## 구조

| 경로 | 설명 |
| --- | --- |
| `src/hal/` | CoreAudio AudioServerPlugIn |
| `src/usb/` | IOUSBLib 등시성 스트리밍 |
| `src/control/` | 코덱 레지스터 bit-bang과 공유 상태 |
| `src/midi/` | USB MIDI 브리지 |
| `panel/` | SwiftUI control panel |
| `tools/` | 역공학·검증 CLI |
| `docs/` | 프로토콜 분석과 검증 기록 |

프로토콜과 검증 상세는 `docs/reverse-engineering/`와 `docs/quality-assurance/`를 참고하세요.
