# 검증 기록

## 환경

- macOS 27.2, arm64 (Apple Silicon)
- 장치: INFRASONIC AMON `1A4E:7021`
- 드라이버: Developer ID 서명, `/Library/Audio/Plug-Ins/HAL/AmonHAL.driver`

## 통과한 검증

### USB 디스크립터

`tools/usbdesc/usbdesc` 실행 결과:

- 구성 1, 인터페이스 2 (class `0xFF`), alt 1에 4 엔드포인트
- `0x81` isoc IN 78B, `0x02` isoc OUT 78B, `0x83` interrupt IN 512B, `0x04` bulk OUT 512B

### 샘플레이트

`GET_CUR` → 44100, `SET_CUR 48000` → `GET_CUR` 48000 확인.

### 등시성 캡처

`tools/capturetest 48000`:

- 전송당 32 microframe, 36바이트/µframe
- 약 48,000 frames/s 캡처
- 3초간 1,073,718바이트

### CoreAudio HAL

`tools/coreaudiotest`:

- `Infrasonic AMON` 장치 발견, 샘플레이트 48000
- 입력/출력 스트림 각 1개
- IOProc 시작·정지 정상
- 입력 RMS `0.001454`, peak `0.498048` (라인 입력)

### 출력

`tools/outputtest`:

- 440Hz 톤을 2초 재생, Start/Stop 정상
- 출력 레벨 `0.2`

`tools/setdefault` + `afplay`:

- AMON을 기본 출력으로 전환, 재생, 복원 정상
- 출력 레벨 약 `0.5`

### 제어 채널

- `/tmp/com.amon.hal.state`에 volume 0을 기록 → 재생 중 출력 레벨 0으로 감소
- volume 0.5 복원 → 소프트웨어 게인 복원
- 입력 소스 MIC/LINE/AUX 전환 시 입력 노이즈 플로어 변화 확인

## 알려진 제한

- **MIDI 입출력 미구현**: `0x83`/`0x04`는 제어에만 사용.
- **표준 macOS 볼륨/뮤트 속성 미노출**: CoreAudio 제어 객체가 이 환경에서 열거되지 않아 패널의 파일 채널을 사용.
- **44.1/88.2/96kHz 미검증**: 48kHz만 실기 검증.
- **펌웨어 행**: 비정상적인 레이트/alt 전환을 반복하면 장치 제어 엔드포인트가 멈출 수 있음. USB 재연결로 복구.
- **서명**: Developer ID 서명이 필요. 로컬 빌드는 `codesign`으로 서명하며 notarization은 하지 않음.
- **파일 채널 보안**: `/tmp` 파일은 같은 사용자 세션에서 접근 가능. 오디오 제어 값만 포함.

## 재검증 절차

```sh
make
codesign --force --options runtime --sign "Developer ID Application: ..." build/AmonHAL.driver
sudo scripts/install.sh
tools/coreaudiotest
tools/outputtest
```

장치가 응답하지 않으면 USB를 재연결한 뒤 다시 실행합니다.
