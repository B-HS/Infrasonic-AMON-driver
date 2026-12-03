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
- 입력 선택·모니터는 코덱 레지스터로 하드웨어 제어

### 제어 채널

CoreAudio의 표준 볼륨/뮤트 속성이 이 환경의 out-of-process HAL에서 노출되지 않아, 패널과 플러그인이 파일로 통신합니다.

- `/tmp/com.amon.hal.state` — 패널이 기록, 플러그인이 50ms 주기로 읽음
  - magic, version, volume, outputMute, inputMute, inputSource, monitor, sequence
- `/tmp/com.amon.hal.levels` — 플러그인이 50ms 주기로 기록, 패널이 읽음
  - magic, sequence, input L/R peak, output L/R peak

## Control panel

SwiftUI 앱입니다.

- CoreAudio 장치 목록에서 `AMON`을 찾아 연결 상태와 샘플레이트 표시
- LINE/MIC, 입력 뮤트, 출력 볼륨/뮤트, 모니터, 링크 UI
- 상태 변경 시 공유 상태 파일을 원자적으로 갱신
- 30Hz로 레벨 파일을 읽어 미터 표시

## 왜 kext/DriverKit이 아닌가

- 원본 kext는 i386/ppc이며 IOUSBFamily 1.9.7 기반이라 최신 macOS에서 로드할 수 없습니다.
- DriverKit USB는 등시성 전송과 AudioDriverKit를 함께 구성해야 하고 배포 서명·권한 부담이 큽니다.
- AudioServerPlugIn + IOUSBLib 조합은 Developer ID 서명만으로 동작하며, 48kHz 입출력을 실기 검증했습니다.
