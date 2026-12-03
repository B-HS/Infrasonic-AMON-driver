# PROCESS — Infrasonic AMON 드라이버 역공학 및 재구현

## Goal

Infrasonic AMON(VID `0x1A4E`, PID `0x7021`)을 최신 macOS(Apple Silicon, macOS 27)에서 동작시키기 위한 USB 오디오 드라이버와 control panel을 구현한다.

## Checklist

### 1차 구현

- [x] 원본 패널/드라이버 DMG 확보 및 MacBinary 해제
- [x] kext/HAL/MIDI 플러그인 추출, 심볼 분석
- [x] USB 디스크립터 확정 (vendor interface, alt 1, 4 endpoints)
- [x] UAC1 샘플레이트 제어 검증 (GET/SET_CUR, 44.1/48/88.2/96)
- [x] 등시성 스트리밍 실측 (48k, 2ch, 24-bit, 36B/µframe)
- [x] AJ bulk 9바이트 패킷 + 코덱 bit-bang 프로토콜 해독
- [x] AudioServerPlugIn HAL 드라이버 구현
- [x] SwiftUI control panel 구현
- [x] 실기 48kHz 입력/출력, 기본 출력 전환, 소프트웨어 볼륨 검증
- [x] docs 작성 및 커밋
- [x] GitHub `B-HS/Infrasonic-AMON-driver` push

### 2차: 패널 전수 역공학과 기능 확장

- [x] 원본 패널 nib UI 전수 매핑 (창 361x288, 6 버튼, 2 fader, 2 dB 텍스트)
- [x] fader 범위 127..255, 기본 255, dB `(raw-255)*0.5` 확인
- [x] CFPreferences 키와 기본값 확인 (`KeyVolume0/1`, `keyMute0/1`, `keyLink`, `keyMonitor`, `keyInputSource`)
- [x] 링크/뮤트/모니터/입력소스 동작 규칙 확인
- [x] `CAmonController` 레지스터 맵과 `PTAJPort` bit-bang 재확인
- [x] AJ 9바이트 패킷, MIDI CPort `0xE0`, interrupt IN 파싱 규칙 확인
- [x] 공유 상태 v3 (L/R 볼륨, 입력 게인, 링크) 구현
- [x] HAL L/R 소프트웨어 게인, 입력 게인/뮤트, Aux, 모니터 구현
- [x] HAL 스트리밍 시작 시 코덱 초기화 (DAC 0 dB, ADC/mux/monitor)
- [x] MIDI 브리지를 CoreMIDI 없는 파일 채널 + USB 패킷으로 재구현
- [x] 패널 CoreMIDI 가상 포트와 MIDI 파일 채널 구현
- [x] 패널 UI를 원본 기능 + Aux/게인/레벨/샘플레이트/항상 위로 확장
- [x] `AudioStreamRangedDescription` 수정으로 4개 샘플레이트 노출
- [x] 44.1/48/88.2/96kHz 입출력 실기 검증
- [x] MIDI out 파일→USB 패킷, MIDI in 파일→CoreMIDI 경로 검증
- [x] 입력 소스/뮤트/게인, 출력 볼륨 dB 감쇠, 모니터 토글 검증
- [x] 패널 스크린샷 확인 (640x732, 연결/레벨/MIDI/레이트 표시)
- [x] MIDI 4바이트 슬롯 + `0xFD` 패딩 수정, 전송 후 제어 레지스터 유지 확인
- [x] 잘못된 MIDI 슬롯으로 stall된 bulk 파이프 복구 (`ClearPipeStall` + USB 재연결)
- [x] 최종 48kHz/96kHz 입출력, codec init, MIDI out/in 재검증
- [x] 패널 기술 정보(hex) 제거 및 README 정리
- [x] 최종 문서 정리 및 커밋·푸시

## 구현 상태

- `AmonHAL.driver`: CoreAudio 장치 열거, 44.1/48/88.2/96kHz 2ch 입출력, 샘플레이트 4개 노출
- 제어: `/tmp/com.amon.hal.state` v3 → HAL이 50ms 주기로 읽어 소프트웨어 게인/뮤트, 하드웨어 입력 선택/모니터/입력 뮤트 적용
- 레벨: `/tmp/com.amon.hal.levels` → 패널이 30Hz로 읽음
- MIDI: 패널 CoreMIDI 가상 포트 ↔ `/tmp/com.amon.hal.midi.{in,out}` ↔ HAL AJ bulk/interrupt
- 패널: `build/panel/Release/AmonPanel.app`, 640x732, 원본 fader/dB/링크/뮤트/모니터 규칙 + 확장 기능

## 남은 제한

- MIDI 입력은 외부 장비 왕복 미검증 (파일→CoreMIDI 경로는 검증)
- 모니터 실제 청취 미검증
- 출력 볼륨은 소프트웨어 게인 (DAC는 0 dB로 초기화)
- 88.2/96kHz 장시간 안정성 미검증
- 버퍼 크기는 호스트 제어, 패널은 표시만
- 패널이 꺼져 있으면 MIDI 가상 포트가 사라짐

## 검증 근거

- `docs/quality-assurance/verification.md`
- `docs/reverse-engineering/device-protocol.md`
- `docs/reverse-engineering/panel.md`
- `tools/`의 재현 도구
