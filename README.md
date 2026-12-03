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

- 🟢 초록: 실기 검증 완료
- 🟡 노랑: 구현됨, 일부 경로/조건 미검증
- 🔴 빨강: 미지원 또는 의도적으로 다르게 구현

### 오디오

| 기능 | 상태 | 비고 |
| --- | --- | --- |
| 48kHz 입력/출력 | 🟢 초록 | 최종 빌드 캡처/재생 확인 |
| 96kHz 입력/출력 | 🟢 초록 | 최종 빌드 캡처/재생 확인 |
| 44.1/88.2kHz 입력/출력 | 🟢 초록 | 실측 확인 |
| 4개 샘플레이트 노출 | 🟢 초록 | CoreAudio에 44.1/48/88.2/96 표시 |
| 입력 소스 Line/Mic/Aux | 🟢 초록 | 소스별 입력 RMS 변화 확인 |
| 입력 뮤트 | 🟢 초록 | 입력 RMS 0 확인 |
| 입력 게인 | 🟡 노랑 | 소프트웨어 게인, 감소 확인. 정밀 dB 캘리브레이션 미검증 |
| 출력 볼륨 | 🟢 초록 | 소프트웨어 게인, dB 감쇠 확인 |
| 출력 뮤트 | 🟡 노랑 | 소프트웨어 경로 구현, 뮤트 상태 직접 레벨 측정은 제한적 |
| 링크 | 🟡 노랑 | 패널 로직 구현, UI 자동화 미검증 |
| 모니터 | 🟡 노랑 | 레지스터 전송 확인, 실제 청취 미검증 |
| 입력/출력 레벨 미터 | 🟢 초록 | 피크 표시 확인 |
| 표준 macOS 볼륨/뮤트 | 🔴 빨강 | 노출되지 않아 패널 사용 |
| 하드웨어 DAC 볼륨 직접 제어 | 🔴 빨강 | 소프트웨어 게인으로 대체, DAC는 0dB 초기화 |

### 패널

| 기능 | 상태 | 비고 |
| --- | --- | --- |
| 원본 패널 기능 재현 | 🟡 노랑 | 구현 완료, 일부 UI 조작 자동화 미검증 |
| dB 표시 | 🟢 초록 | `(raw-255)*0.5` |
| 설정 저장 | 🟡 노랑 | 키/기본값 구현, 재시작 왕복 미검증 |
| Restore Defaults | 🟡 노랑 | 로직 구현, UI 클릭 미검증 |
| Always on Top | 🟡 노랑 | 로직 구현, UI 클릭 미검증 |
| AUX 입력 | 🟢 초록 | 입력 RMS 변화 확인 |
| 샘플레이트 선택 | 🟡 노랑 | CoreAudio API 경로 확인, 패널 클릭 미검증 |
| 버퍼 크기 | 🟡 노랑 | 호스트가 결정, 패널은 표시만 |
| 원본 UI 이미지/Help 메뉴 | 🔴 빨강 | 픽셀 동일 재현 대신 기능 UI로 대체 |

### MIDI / 배포

| 기능 | 상태 | 비고 |
| --- | --- | --- |
| MIDI 가상 포트 | 🟢 초록 | `AMON MIDI In/Out` 생성 확인 |
| MIDI Out | 🟡 노랑 | USB 4+2 패킷 전송 확인, 외부 장비 수신 미검증 |
| MIDI In | 🟡 노랑 | 파일→CoreMIDI 경로 확인, USB 외부 입력 미검증 |
| 외부 MIDI 장비 왕복 | 🔴 빨강 | 미검증 |
| 패널 종료 시 MIDI | 🔴 빨강 | 패널이 포트를 만들므로 미지원 |
| Apple Silicon 현재 Mac | 🟢 초록 | 실기 검증 |
| Intel Mac | 🔴 빨강 | 현재 arm64 빌드, universal 빌드 필요 |
| macOS 13–26 | 🟡 노랑 | 최소 버전 명시와 추가 검증 필요 |
| Developer ID 서명 | 🟢 초록 | 로컬 설치 확인 |
| Notarization | 🔴 빨강 | 미적용 |
| GitHub Actions | 🔴 빨강 | 워크플로 없음, 추후 추가 예정 |
| 다중 AMON | 🔴 빨강 | 단일 장치/고정 UID |
| 88.2/96kHz 장시간 안정성 | 🟡 노랑 | 짧은 구간만 검증 |
| 펌웨어 stall 복구 | 🟡 노랑 | `ClearPipeStall` 재시도, 완전 정지 시 USB 재연결 |

초록은 실제 장치로 확인한 항목, 노랑은 코드나 일부 경로만 확인한 항목, 빨강은 미지원이거나 원본과 다르게 구현한 항목입니다. 상세 근거는 `docs/quality-assurance/verification.md`에 있습니다.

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
