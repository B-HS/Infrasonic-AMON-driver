# 아키텍처

## 드라이버

`AmonHAL.driver`는 CoreAudio **AudioServerPlugIn**입니다. kext나 DriverKit dext 없이 사용자 공간에서 USB 등시성 전송을 직접 수행합니다.

- 대상: `/Library/Audio/Plug-Ins/HAL/AmonHAL.driver`
- 번들 ID: `com.amon.hal`
- Developer ID 서명 필요 (macOS 26+는 ad-hoc 서명 HAL 플러그인을 AMFI에서 거부)
- CoreAudio 객체
  - PlugIn `1`
  - Box `2` (장치 열거에 필요, acquired)
  - Device `3` (UID `AMON-1A4E-7021`)
  - Stream Input `4`, Stream Output `5`
- 노출 포맷: 32-bit float, 2ch, interleaved, 44.1/48/88.2/96kHz
- IO
  - `StartIO`에서 USB 인터페이스 alt 1 선택 후 등시성 전송 시작
  - 4ms 전송 4개를 in flight로 유지
  - 입력: USB 24-bit packed → float, 링 버퍼 경유
  - 출력: float → 24-bit packed, 링 버퍼 경유
- 출력 볼륨·뮤트는 HAL 내부 소프트웨어 게인으로 적용 (레벨 미터와 일치)
  - 패널은 원본과 같은 `127..255` fader 값을 `10^(((raw-255)*0.5)/20)` 선형 게인으로 변환해 state 파일에 기록
  - 스트리밍 시작 시 DAC 레지스터를 `0xFF`(0 dB)로 초기화해 하드웨어 감쇠가 중복되지 않게 함
- 입력 게인과 입력 뮤트는 소프트웨어 게인, 입력 선택·모니터는 코덱 레지스터로 하드웨어 제어
  - 입력 뮤트 변경 시 ADC `0x0E/0x0F`에도 mute bit를 기록
- 샘플레이트는 UAC1 endpoint 제어로 설정하고, CoreAudio에는 `AudioStreamRangedDescription` 배열로 4개 레이트를 노출

### 제어 채널

CoreAudio의 표준 볼륨/뮤트 속성이 이 환경의 out-of-process HAL에서 노출되지 않아, 패널과 플러그인이 파일로 통신합니다.

- `/tmp/com.amon.hal.state` — 패널이 기록, 플러그인이 50ms 주기로 읽음
  - magic, version(3), volumeLeft, volumeRight, inputGain, outputMute, inputMute, inputSource, monitor, link, sequence
  - `volumeLeft/Right`, `inputGain`은 선형 게인(0..1)
  - `inputSource`는 0=Line, 1=Mic, 2=Aux
- `/tmp/com.amon.hal.levels` — 플러그인이 50ms 주기로 기록, 패널이 읽음
  - magic, sequence, input L/R peak, output L/R peak
- `/tmp/com.amon.hal.midi.out` — 패널이 기록, 플러그인이 읽어 bulk OUT으로 전송
- `/tmp/com.amon.hal.midi.in` — 플러그인이 interrupt IN에서 읽어 기록, 패널이 읽어 CoreMIDI로 전송
  - 두 MIDI 파일 모두 magic, version(1), sequence, length, 256바이트 payload 레이아웃

### MIDI 경로

- HAL 샌드박스에서는 `MIDIClientCreate`가 거부되므로 플러그인은 CoreMIDI를 직접 사용하지 않습니다.
- 플러그인의 `MIDIBridge`가 bulk OUT `0x04`로 9바이트 패킷(4+4 MIDI 슬롯 + CPort `0xE0`)을 보내고, interrupt IN `0x83`에서 MIDI를 읽어 파일로 기록합니다.
  - 두 슬롯은 서로 다른 MIDI 포트의 스트림입니다. 단일 포트 구현은 4바이트 그룹을 첫 슬롯에 넣고 둘째 슬롯을 `0xFD`로 채웁니다.
  - 잘못된 슬롯 분할은 장치의 bulk 파이프를 stall시키므로 `ClearPipeStall` 재시도를 둡니다.
- 패널 앱이 `AMON MIDI In`(destination)과 `AMON MIDI Out`(source) 가상 포트를 만들고, 파일 채널을 통해 플러그인과 바이트를 중계합니다.
- 따라서 MIDI 포트는 패널이 실행 중일 때 제공되며, 패널의 무음 IOProc이 오디오 스트리밍을 유지합니다.

## Control panel

SwiftUI 앱입니다.

- CoreAudio 장치 목록에서 `AMON`을 찾아 연결 상태, 샘플레이트, 버퍼 프레임 표시
- LINE/MIC/AUX, 입력 뮤트, 입력 게인, 출력 L/R 볼륨, 출력 뮤트, 모니터, 링크 UI
- 원본 패널과 같은 `127..255` fader와 `(raw-255)*0.5` dB 표시
- 링크가 켜져 있으면 한쪽 fader 변경이 다른 쪽에 복사됨
- 입력 뮤트 중에는 모니터가 켜지지 않고, 입력 뮤트를 켜면 모니터가 꺼짐
- 원본 CFPreferences 키(`KeyVolume0/1`, `keyMute0/1`, `keyLink`, `keyMonitor`, `keyInputSource`)와 같은 이름으로 설정 저장
- 추가 설정: 입력 게인, 샘플레이트, 항상 위
- 상태 변경 시 공유 상태 파일을 원자적으로 갱신
- 30Hz로 레벨 파일을 읽어 미터 표시
- 패널이 열려 있는 동안 무음 CoreAudio IOProc을 유지해 HAL 스트리밍, 레벨, 하드웨어 제어, MIDI를 활성화

## 왜 kext/DriverKit이 아닌가

- 원본 kext는 i386/ppc이며 IOUSBFamily 1.9.7 기반이라 최신 macOS에서 로드할 수 없습니다.
- DriverKit USB는 등시성 전송과 AudioDriverKit를 함께 구성해야 하고 배포 서명·권한 부담이 큽니다.
- AudioServerPlugIn + IOUSBLib 조합은 Developer ID 서명만으로 동작하며, 44.1/48/88.2/96kHz 입출력을 실기 검증했습니다.
