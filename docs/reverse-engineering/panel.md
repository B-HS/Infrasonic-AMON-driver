# 원본 AMON Control Panel 역공학

원본 `AMON.app`(2008, i386/ppc)의 UI, 설정 저장, 코덱 제어, MIDI 경로를 정리한다. 근거는 `AMON.app/Contents/MacOS/AMON`, `AMON.app/Contents/Resources/English.lproj/MainMenu.nib`, `work/analysis/panel-i386-annotated.txt`, `work/analysis/panel-objc.txt`, `work/analysis/kext-i386.dis`이다.

## 1. UI 구성

- 창: `361 x 288`, 제목 `AMON`
- 배경: `back_on`/`back_off` 이미지 뷰 두 장을 겹쳐 연결/해제 상태를 표시
- 컨트롤

| 컨트롤 | 프레임 | 이미지 | 액션 |
| --- | --- | --- | --- |
| MIC | `{{44,168},{36,29}}` | `mic_off`/`mic_on` | `mic:` |
| LINE | `{{44,125},{36,29}}` | `line_off`/`line_on` | `line:` |
| INPUT MUTE | `{{51,47},{22,17}}` | `imute_off`/`imute_on` | `imute:` |
| OUTPUT MUTE | `{{51,30},{22,17}}` | `omute_off`/`omute_on` | `omute:` |
| MONITOR | `{{114,29},{22,18}}` | `mon_off`/`mon_on` | `monitor:` |
| LINK | `{{114,47},{22,17}}` | `link_off`/`link_on` | `link:` |
| 좌 볼륨 | `{{103,86},{21,149}}` | 세로 슬라이더 | `OnVolumeLeft:` |
| 우 볼륨 | `{{126,86},{21,149}}` | 세로 슬라이더 | `OnVolumeRight:` |
| 좌 dB | `{{96,66},{31,12}}` | 텍스트 | `infoLeft` |
| 우 dB | `{{121,66},{30,12}}` | 텍스트 | `infoRight` |

- 메뉴: About, Help, Hide, Quit, Config(Top Window, Restore Default)
- 레벨 미터, 입력 게인, Aux, 샘플레이트, 버퍼 UI는 원본 패널에 없다.

## 2. 볼륨과 dB 표시

- 두 슬라이더 모두 `minValue = 127`, `maxValue = 255`, 기본값 `255`, `continuous = false`.
- dB 표시는 `sprintf("%.1f", (value - 255) * 0.5)`이다. 즉 255 = `0.0`, 127 = `-64.0`.
- 원본은 이 값을 하드웨어 DAC 볼륨 레지스터에 그대로 기록한다.
- 링크가 켜져 있으면 한쪽 슬라이더를 움직일 때 다른 쪽도 같은 값으로 복사한다(`OnVolumeLeft`는 `m_newConfig.m_nLink`, `OnVolumeRight`도 같은 값 확인).

## 3. 설정 저장

`AppController`의 `CONFIGURATION_TAG`는 다음 구조체다.

```c
struct CONFIGURATION_TAG {
  int m_nVolume[2];
  int m_nLink;
  int m_nMute[2];
  int m_nMon;
  int m_nInputSource;
};
```

- CFPreferences 키는 `stringWithFormat:@"%@%d"`로 만든다.
  - `KeyVolume0`, `KeyVolume1`
  - `keyMute0`, `keyMute1`
  - `keyLink`
  - `keyMonitor`
  - `keyInputSource`
- 앱 번들 ID는 `com.yourcompany.AmonPanel`이다.
- 기본값
  - 볼륨 `255`, `255`
  - 링크 `1`
  - 뮤트 `0`, `0`
  - 모니터 `0`
  - 입력 소스 `0`(Line)
- `loadConfiguration`은 키가 하나라도 없으면 `loadDefault`로 전체를 기본값으로 되돌린다.
- 설정은 기기 분리(`onDetached`)와 앱 종료(`applicationWillTerminate:`) 시 저장된다.
- `OnRestoreDefault:`는 `m_defConfig`를 `0xFF`로 채운 뒤 `loadDefault`를 호출하고 컨트롤러/UI를 갱신한다.

## 4. 동작 규칙

- `line:`은 `m_nInputSource = 0`, `mic:`은 `m_nInputSource = 1`로 두고 즉시 적용한다.
- `monitor:`는 입력 뮤트가 켜져 있으면 아무 것도 하지 않는다.
- `imute:`로 입력 뮤트를 켜면 모니터를 강제로 끈다.
- `omute:`는 출력 뮤트만 토글한다.
- `link:`는 기존 링크 상태를 반전한다.
- `updateController`는 변경된 항목만 적용한다.
  - 입력 뮤트 변경: `SetVolume(0, 0xff, 0xff, mute)`
  - 출력 볼륨/뮤트 변경: `SetVolume(1, left, right, mute)`
  - 모니터 변경: `SetMonitor`
  - 입력 소스 변경: `SetInputSelect`
- `updateDisplay`는 슬라이더, dB 텍스트, 버튼 상태를 설정 값에 맞춘다.
- `OnTopWindow:`는 창 레벨을 `CGWindowLevelForKey(10)`(항상 위)와 `CGWindowLevelForKey(4)`(보통) 사이에서 토글한다.

## 5. 코덱 레지스터

`CAmonController`는 `0x9F`를 base로 16비트 워드를 bit-bang한다.

- 워드: `(address << 9) | (value & 0x1FF)`
- 16비트를 MSB부터 두 바이트씩 전송하고, 마지막에 `0x9F`, `0x1F`, `0x9F`를 보낸다.
- 총 35바이트를 bulk OUT `0x04`의 9바이트 패킷으로 보낸다.
  - 슬롯 `[0..3]`, `[4..7]`은 `0xFD`
  - `[8]`이 CPort 바이트

| 주소 | 의미 | 값 |
| --- | --- | --- |
| `0x03` | DAC 좌 볼륨 | `0x100 \| volume` |
| `0x04` | DAC 우 볼륨 | `0x100 \| volume` |
| `0x0D` | ADC 초기화 | `0x00` |
| `0x0E` | ADC 좌 볼륨 | `0x100 \| volume` |
| `0x0F` | ADC 우 볼륨 | `0x100 \| volume` |
| `0x15` | 입력 선택 | Line `0x10`, Mic `0x08`, Aux `0x04` |
| `0x16` | 모니터 | On `0x05`, Off `0x01` |

- 뮤트는 볼륨 `0` + mute bit `0x100`을 쓴다.
- `CAmonController` 생성자 기본 캐시는 ADC `0xCF`, DAC `0xFF`, 모니터 off, 입력 Line, base `0x9F`이다.
- `Init`은 입력 Line, ADC `0xCF`, DAC `0xFF`, 모니터 off, `0x0D = 0`을 차례로 적용한다.

## 6. AJ/MIDI 패킷

kext의 AJ는 bulk OUT `0x04`로 9바이트 패킷을 보낸다.

```
[0..3]   MIDI 포트 0의 4바이트 슬롯
[4..7]   MIDI 포트 1의 4바이트 슬롯
[8]      CPort
```

- 두 슬롯은 **서로 다른 MIDI 포트의 바이트 스트림**이다. 하나의 MIDI 메시지를 두 슬롯에 나누어 넣으면 안 된다.
- kext의 `MidiDevice::Send`는 endpoint 0/1에 따라 `Queue256` 두 개(0x30c/0x414)로 나누어 넣고, AJ 출력 루틴은 패킷마다 각 큐에서 4바이트씩 읽는다.
- AMON 단일 포트 구현에서는 4바이트 그룹을 모두 `[0..3]`에 넣고 `[4..7]`은 `0xFD`로 채운다. 6바이트 메시지는 `4바이트 + 2바이트` 두 패킷이 된다.
- 잘못된 예: `[90 3C 64 80] [3C 00 FD FD]`처럼 8바이트를 두 슬롯에 나누면 두 번째 슬롯이 상태 바이트 없이 시작해 장치가 bulk 파이프를 stall시킨다. 실기에서 확인했다.
- CPort 값
  - 기본 `0xE0`
  - `isPloytecBulkDevice`이면 `0xFF`
  - AMON `1A4E:7021`은 Ploytec 목록(`0A4A`, `0A92` 등)에 없으므로 `0xE0`
  - 패널의 bit-bang 제어는 `0x9F` 계열을 사용한다.
- 입력은 interrupt IN `0x83`의 9바이트 패킷에서 `[0..7]`을 읽고 `0xFD`를 제외해 MIDI 바이트를 복원한다. 두 슬롯을 모두 읽어 하나의 소스로 합친다.
- kext의 `MidiRB::initWriteMidiEv`는 8바이트를 `0xFD`로 채우고 별도 4바이트를 `0x55`로 초기화한다. 실제 AMON 경로에서는 AJ 출력 루틴이 4+4+cport 레이아웃을 사용한다.

## 7. 샘플레이트와 스트리밍 포맷

- UAC1 스타일 endpoint 제어: `0xA2/0x81/0x0100/0x0081`, 3바이트 little-endian.
- 지원: 44100, 48000, 88200, 96000.
- 2ch, 24-bit packed LE.
- 1ms USB frame = 8 microframe.
- microframe당 샘플 수와 바이트

| rate | samples/µframe | bytes/µframe |
| --- | --- | --- |
| 44100 | 5/6 교대 | 30/36 |
| 48000 | 6 | 36 |
| 88200 | 11/12 교대 | 66/72 |
| 96000 | 12 | 72 |

- CoreAudio의 `kAudioStreamPropertyAvailablePhysicalFormats`는 `AudioStreamRangedDescription` 배열이어야 한다. `AudioStreamBasicDescription` 배열로 반환하면 CoreAudio가 2개 레이트만 인식한다.

## 8. 패널에 없던 지원 기능

| 기능 | 근거 | 구현 |
| --- | --- | --- |
| Aux 입력 | 레지스터 `0x15 = 0x04` | 패널에 AUX 버튼 추가 |
| ADC 입력 게인 | 레지스터 `0x0E/0x0F` | 입력 게인 슬라이더(소프트웨어 게인) |
| 샘플레이트 선택 | UAC1 GET/SET_CUR | 패널에 44.1/48/88.2/96 선택 |
| 레벨 미터 | 오디오 스트림에서 계산 | 입력/출력 피크 미터 |
| MIDI 입출력 | AJ bulk/interrupt, kext MidiUserClient | 패널이 CoreMIDI 가상 포트와 `/tmp` 채널 제공 |
| 버퍼 크기 | CoreAudio host 속성 | 표시만 하고 호스트가 결정 |

원본 패널의 출력 볼륨/뮤트는 DAC 레지스터로 구현되지만, 재구현에서는 재생 안정성과 레벨 미터 일치를 위해 HAL 내부 소프트웨어 게인으로 적용한다. 스트리밍 시작 시 DAC를 `0xFF`(0 dB)로 초기화해 하드웨어 감쇠가 겹치지 않게 한다. 입력 뮤트는 소프트웨어와 ADC 레지스터를 함께 사용한다.
