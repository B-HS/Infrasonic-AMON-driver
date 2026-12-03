# 검증 기록

## 환경

- macOS 27.2, arm64 (Apple Silicon)
- 장치: INFRASONIC AMON `1A4E:7021`
- 드라이버: Developer ID 서명, `/Library/Audio/Plug-Ins/HAL/AmonHAL.driver`
- 패널: `build/panel/Release/AmonPanel.app`, `~/Applications/AmonPanel.app`

## 통과한 검증

### USB 디스크립터

`tools/usbdesc/usbdesc` 실행 결과:

- 구성 1, 인터페이스 2 (class `0xFF`), alt 1에 4 엔드포인트
- `0x81` isoc IN 78B, `0x02` isoc OUT 78B, `0x83` interrupt IN 512B, `0x04` bulk OUT 512B

### 샘플레이트 노출

`tools/ratetest`:

```
available size=64 count=4
available=44100.0..44100.0
available=48000.0..48000.0
available=88200.0..88200.0
available=96000.0..96000.0
```

`AudioStreamRangedDescription` 배열로 반환하도록 수정한 뒤 CoreAudio가 4개 레이트를 모두 인식했습니다.

### 입력 캡처

`tools/coreaudiotest` (각 레이트에서 약 4초):

| rate | callbacks | frames | rms | peak |
| --- | --- | --- | --- | --- |
| 44100 | 172 | 176128 | 0.000052 | 0.007757 |
| 48000 | 188 | 192512 | 0.000063 | 0.007689 |
| 88200 | 345 | 353280 | 0.000098 | 0.001190 |
| 96000 | 375 | 384000 | 0.000099 | 0.000996 |

48kHz와 96kHz는 최종 빌드에서 다시 측정했습니다. 44.1/88.2kHz는 스트리밍 코드가 같은 시점의 측정값입니다. 입력 RMS/peak는 연결된 입력 신호에 따라 달라집니다.

### 출력 재생

`tools/defaultout AMON` + `afplay /tmp/tone.wav` 동안 `/tmp/com.amon.hal.levels`의 output peak:

| rate | output L | output R |
| --- | --- | --- |
| 44100 | 약 0.575 | 약 0.533 |
| 48000 | 약 0.350 | 약 0.292 |
| 88200 | 약 0.470 | 약 0.475 |
| 96000 | 약 0.448 | 약 0.581 |

### 입력 소스와 게인

`tools/statectl.py`로 상태를 바꾸고 `tools/coreaudiotest`로 측정:

- Line: rms `0.000157`, peak `0.054688`
- Mic: rms `0.000259`, peak `0.001919`
- Aux: rms `0.000053`, peak `0.000286`

입력 소스별로 노이즈 플로어가 달라지는 것을 확인했습니다.

- 입력 뮤트 on: rms `0.000000`, peak `0.000000`
- 입력 게인 raw 200: rms/peak가 감소
- 입력 뮤트 off/게인 255 복원 후 정상

### 출력 볼륨과 뮤트

- raw 255(0.0 dB): output 약 `0.53`
- raw 200(-27.5 dB): output 약 `0.019` (`10^(-27.5/20) ≈ 0.042` 감쇠와 일치하는 범위)
- raw 255 복원 시 출력 레벨 복귀
- 출력 뮤트 시 소프트웨어 게인 0 적용

### 모니터와 입력 선택

- `monitor=1` → `monitor=0` 전환 후에도 장치와 스트리밍이 유지됨
- `source=line/mic/aux` 전환 후 캡처가 계속 동작함

### MIDI

- 패널 실행 시 CoreMIDI에 `AMON MIDI In`(destination), `AMON MIDI Out`(source) 생성 확인
- `tools/midisend`로 6바이트 Note On/Off를 보내면 `/tmp/com.amon.hal.midi.out`에 기록되고 HAL 로그에 `MIDI out packet 1 (4 bytes)`, `packet 2 (2 bytes)` 확인
- 10바이트 메시지는 `4 + 4 + 2` 세 패킷으로 전송
- MIDI 전송 직후 `source=mic`/`line` 제어를 보내 `ok=1`을 확인해 bulk 파이프가 stall되지 않음을 확인
- `/tmp/com.amon.hal.midi.in`에 MIDI 바이트를 기록하면 패널의 `AMON MIDI Out` 소스로 전달되는 것을 `tools/midirecv`로 확인 (`90 43 64 80 43 00`)
- 잘못된 8바이트 분할(`4+4`에 한 메시지를 나눔)은 장치 bulk 파이프를 stall시켰고, 4바이트 슬롯 + `0xFD` 패딩으로 수정한 뒤 정상 동작

### 패널

- `Infrasonic AMON` 장치 검색, 연결 상태, 48.0kHz/512 frames 표시
- 96kHz 선택 시 96.0kHz 표시, 48kHz 복귀 확인
- 연결 상태, 입력/출력 레벨, MIDI READY, 샘플레이트 Picker, Always on Top, Restore Defaults 표시
- 원본과 같은 127..255 세로 fader, `0.0 dB` 표시, LINK, INPUT/OUTPUT MUTE, MONITOR, LINE/MIC/AUX
- `Always on Top`, `Restore Defaults`, 샘플레이트 선택, 입력/출력 레벨 미터
- 패널의 무음 IOProc이 스트리밍을 유지해 레벨과 하드웨어 제어가 동작

## 미검증 / 제한

- **MIDI 입력의 USB interrupt 경로**: 외부 MIDI 장비를 연결한 왕복 검증은 하지 않았습니다. 파일 채널에서 CoreMIDI 소스까지의 경로는 검증했습니다.
- **MIDI with panel closed**: 가상 포트를 패널이 만들기 때문에 패널이 꺼져 있으면 MIDI 포트가 사라집니다.
- **모니터 실제 청취**: 레지스터 전송과 장치 행 없음만 확인했고, 실제 모니터 소리는 확인하지 않았습니다.
- **하드웨어 DAC 볼륨**: 출력 볼륨은 소프트웨어 게인입니다. 스트리밍 시작 시 DAC를 0 dB로 초기화합니다.
- **장시간 안정성**: 88.2/96kHz는 짧은 캡처/재생만 확인했습니다.
- **버퍼 크기**: CoreAudio 호스트가 결정하며 패널은 현재 값을 표시만 합니다.
- **펌웨어 행**: 비정상적인 레이트/alt 전환을 반복하거나 잘못된 MIDI 슬롯을 보내면 장치 제어/bulk 엔드포인트가 멈출 수 있음. 잘못된 슬롯은 수정했고 `ClearPipeStall` 재시도를 추가했지만, 완전히 멈추면 USB 재연결로 복구.

## 재검증 절차

```sh
make
make panel
sudo scripts/install.sh
open ~/Applications/AmonPanel.app

tools/ratetest 44100
tools/coreaudiotest
tools/defaultout AMON
afplay /tmp/tone.wav
tools/defaultout restore

tools/statectl.py --source aux --imute 0 --gain 255
tools/coreaudiotest

tools/midilist
tools/midisend
tools/midirecv
```

장치가 응답하지 않으면 USB를 재연결한 뒤 다시 실행합니다.
