# PROCESS — Infrasonic AMON 드라이버 역공학 및 재구현

## Goal

Infrasonic AMON(VID `0x1A4E`, PID `0x7021`)을 최신 macOS(Apple Silicon, macOS 27)에서 동작시키기 위한 USB 오디오 드라이버와 control panel을 구현한다.

## Checklist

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

## 구현 상태

- `AmonHAL.driver`: CoreAudio 장치 열거, 48kHz 2ch 입출력, 샘플레이트 노출
- 제어: `/tmp/com.amon.hal.state` → HAL이 50ms 주기로 읽어 소프트웨어 볼륨/뮤트, 하드웨어 입력 선택/모니터 적용
- 레벨: `/tmp/com.amon.hal.levels` → 패널이 30Hz로 읽음
- 패널: `build/panel/Release/AmonPanel.app`

## 남은 제한

- MIDI 입출력 미구현
- 44.1/88.2/96kHz 실기 미검증
- 표준 macOS 볼륨/뮤트 속성 미노출 (패널 사용)
- 반복적인 비정상 레이트/alt 전환 후 장치 펌웨어가 멈출 수 있음 → USB 재연결

## 검증 근거

- `docs/quality-assurance/verification.md`
- `docs/reverse-engineering/device-protocol.md`
- `tools/`의 재현 도구
