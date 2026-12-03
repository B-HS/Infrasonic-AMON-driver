# AMON USB 프로토콜 역공학

## 1. 장치

- 제조사: INFRASONIC, 제품: AMON
- VID `0x1A4E`(6734), PID `0x7021`(28705)
- bcdUSB 2.00, bcdDevice 1.00, 시리얼 없음
- 구성 1개, 인터페이스 2개, 둘 다 `bInterfaceClass = 0xFF`

### 엔드포인트

| 주소 | 타입 | maxPacket | interval | 용도 |
| --- | --- | --- | --- | --- |
| `0x81` | isochronous IN | 78 | 1 | 오디오 캡처 |
| `0x02` | isochronous OUT | 78 | 1 | 오디오 재생 |
| `0x83` | interrupt IN | 512 | 4 | MIDI/제어 입력 |
| `0x04` | bulk OUT | 512 | 4 | MIDI/제어 출력 |

- 인터페이스 1의 alt 1에서만 엔드포인트가 존재합니다.
- macOS 기본 UAC 드라이버는 바인딩하지 않습니다.

## 2. 샘플레이트 제어

UAC1 스타일 클래스 요청을 vendor 인터페이스에 보냅니다.

- GET_CUR: `bmRequestType=0xA2`, `bRequest=0x81`, `wValue=0x0100`, `wIndex=0x0081`, 길이 3
- SET_CUR: `bmRequestType=0x22`, `bRequest=0x01`, 동일 `wValue/wIndex`, 3바이트 little-endian
- 지원 레이트: 44100, 48000, 88200, 96000
- 48kHz에서 `0x00BB80` 확인

## 3. 등시성 스트리밍

- IOUSBLib의 isochronous frame은 1ms USB frame이며, high-speed에서는 1ms 안에 8개의 microframe이 들어갑니다.
- 48kHz/2ch/24-bit: microframe당 6 샘플 × 2ch × 3B = **36바이트**
- 44.1kHz: 5/6 샘플(30/36B), 88.2kHz: 11/12(66/72B), 96kHz: 12(72B)
- 검증된 전송 설정: 32 microframe(4ms) 단위, 4개 in flight, 요청 크기 36B/µframe
- kext 분석상 `numFrames`는 microframe 단위, `frameStart`는 1ms 버스 프레임 단위입니다.
- CoreAudio HAL에서 사용 가능한 포맷을 노출할 때 `AudioStreamRangedDescription` 배열을 사용해야 합니다. `AudioStreamBasicDescription` 배열로 반환하면 CoreAudio가 일부 레이트만 인식합니다.

## 4. 코덱 제어 (bit-bang)

패널은 16비트 레지스터 쓰기를 base `0x9F`로 bit-bang합니다.

- 16비트 워드 = `(address << 9) | (value & 0x1FF)`, MSB부터 전송
- bit 0: `0x9F`, `0xBF` / bit 1: `0xDF`, `0xFF`
- 종료: `0x9F`, `0x1F`, `0x9F`
- 총 35바이트

전송은 bulk OUT `0x04`의 **9바이트 패킷**으로 합니다.

```
[0..7]  0xFD (빈 MIDI 슬롯 4+4)
[8]     CPort 바이트 1개
```

- 패킷당 CPort 바이트 1개씩, 순서대로 전송
- 스트리밍이 활성화된 상태에서만 전송이 완료됩니다.
- 1ms 간격으로 보내면 안정적으로 적용됩니다.
- `[0..3]`과 `[4..7]`은 서로 다른 MIDI 포트의 4바이트 슬롯입니다. 하나의 메시지를 두 슬롯에 나누어 넣지 않습니다.
- 단일 포트 구현은 4바이트 그룹을 `[0..3]`에 넣고 `[4..7]`은 `0xFD`로 채웁니다. 6바이트 메시지는 4바이트 + 2바이트 두 패킷이 됩니다.
- MIDI CPort는 AMON에서 `0xE0`입니다. kext의 `isPloytecBulkDevice`는 `0A4A`, `0A92` 등만 참이므로 `1A4E:7021`은 `0xFF` 경로가 아닙니다.
- 패널의 bit-bang 제어는 CPort `0x9F` 계열을 사용합니다. 따라서 MIDI와 제어는 같은 bulk 엔드포인트를 공유하지만 CPort로 구분됩니다.

### 레지스터 맵

| 주소 | 의미 | 값 |
| --- | --- | --- |
| `0x03`/`0x04` | DAC 좌/우 볼륨 | bit8 + 8비트 볼륨 |
| `0x0E`/`0x0F` | ADC 좌/우 볼륨 | bit8 + 8비트 볼륨 |
| `0x15` | 입력 선택 | Line `0x10`, Mic `0x08`, Aux `0x04` |
| `0x16` | 모니터 | On `0x05`, Off `0x01` |
| `0x0D` | 초기화 | `0x00` |

입력 선택은 실기에서 소스별 노이즈 플로어 변화로 동작을 확인했습니다. 출력 볼륨/뮤트는 HAL 소프트웨어 게인으로 구현했습니다.

## 5. 원본 소프트웨어 분석

- 패널: `AMON.app` (2008, i386/ppc) — `CAmonController`가 `WriteRegister`/`SetVolume`/`SetInputSelect`/`SetMonitor`로 위 레지스터를 기록
- kext: `com.simsaudio.amon.usbdriver` 1.4.5, `PGKernelDeviceAMON`, i386/ppc
  - `AudioUserClientAMON`: 공유 메모리 오디오 스트리밍
  - `CtrlUserClientAMON`: `PT_Dispatch` 0x104바이트 제어
  - `MidiUserClientAMON`: MIDI
- HAL 플러그인: `com.simsaudio.amon.hal` (2008, i386/ppc). kext와 공유 메모리로 통신하며 CoreAudio HAL 플러그인으로 동작
- MIDI 드라이버: 별도 `.plugin`
- kext의 AJ 클래스는 bulk OUT 0x04로 9바이트 패킷(4+4 MIDI + 1 CPort)을 보내고 interrupt IN 0x83으로 MIDI/제어를 받습니다. AMON의 레벨 정보 경로는 kext에서 비활성(항상 0)이라, 레벨은 오디오 스트림에서 직접 계산했습니다.

패널 UI, 설정 키, dB 공식, 레지스터 동작의 상세는 `docs/reverse-engineering/panel.md`에 정리했습니다.

## 6. 원본 아티팩트

원본 DMG는 MacBinary II로 감싸져 있어 128바이트 헤더를 제거해야 마운트됩니다.

```sh
python3 - <<'PY'
import struct
b=open('Infrasonic_AMON_Driver_1.4.5.dmg','rb').read()
dlen,rlen=struct.unpack('>II', b[83:91])
open('/tmp/driver.dmg','wb').write(b[128:128+dlen])
PY
```

- kext SHA-256: `8edf4de1712686b534370c43822ff85bcf8db956942b9054f5a0f4c617fc9906`
- HAL plugin SHA-256: `d46bfb3636677eb166007430069fc0f4396ce59d6c61b9acac7fd272ed083c0e`
- panel SHA-256: `e60c2b27cbf685ccee4356bf85e79f9b6d3ed6dfc4c27ffd2bd1cc427550f640`
