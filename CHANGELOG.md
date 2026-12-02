# 변경 이력

Git 커밋·태그, 단계별 소스와 실험 보고서에서 확인된 변경을 기록한다. 날짜는 해당 Git 커밋의 기록일이다.

## MK4 — 계획

- 로컬 `mk4`는 MK3 최종 커밋을 가리킨다. 검증된 상태를 기준으로 향후 성능 최적화를 검토할 예정이다.
- 최적화 구현 및 실측 결과는 아직 없다.

## MK3 v1.0 — 2026-12-02

기준 커밋 `de2a708`, 태그 [`mk3-v1.0`](https://github.com/hiki-HSR/baremetal-whisper-pi5/tree/mk3-v1.0).

- Pi 5 RP1 I2S 입력과 INMP441 Right Channel 실시간 수집을 구현했다.
- GPIO14/15 UART 양방향 제어와 Windows Python GUI를 추가했다. 스페이스바로 녹음을 시작·종료하고, 펌웨어에 15초 상한을 구현했다.
- MK2의 Whisper 모델·상태 재사용을 상시 실행 흐름에 적용했다. 한국어 추론 결과와 성능을 UART로 전송한 후 `READY`로 복귀한다.
- USB의 기존 PCM 경로를 유지하고 WAV 입력을 추가했다.
- 별도 HDMI·UART 디버그 이미지를 만들고 초기화 단계, 진행 상태와 오류를 출력했다.
- 실기기에서 HDMI 부팅 진단, USB FAT, 모델 로딩, INMP441 녹음, UART/GUI, 4코어 한국어 추론과 결과 전송을 확인했다. [성공 로그와 미검증 범위](mk3/TESTING.md)

## MK2 — 2026-12-02 기준

기준 커밋 `ecd1b6e`. 이력에서 `881e7af`는 추론 프로파일링, `17d2472`는 CPU `-O3`와 초기 벤치마크, `02cddcc`는 협력형 스레딩 보존, `018a804`와 `ecd1b6e`는 물리 멀티코어 실험과 벤치마크 통합을 기록한다.

- ARM64 하드웨어 카운터를 사용해 모델 로딩과 추론을 계측했다. 하드웨어 타이머를 이용한 최초 단일 추론 측정은 MK1 기록에도 있다.
- Circle 협력형 스레드 실험을 거쳐 물리 코어 워커와 배리어를 구현했다. 동일 PCM과 기준 결과로 1·2·4코어 모드를 비교했다.
- 성능·진단 계측 및 CSV 로그를 구성했다. 자동 벤치마크 v2는 모델과 추론 상태를 재사용해 한 부팅에서 9회 완료했다. [프로파일링](docs/MK2_PROFILING.md) · [최종 벤치마크](mk2-08e-2/FINAL_REPORT.md)

## MK1 — 2026-11-24

기준 커밋 `b6645c6`, 태그 [`mk1`](https://github.com/hiki-HSR/baremetal-whisper-pi5/tree/mk1).

- Raspberry Pi 5에서 Circle·circle-stdlib 기반 베어메탈 부팅과 USB 파일 접근을 구성했다.
- Whisper와 ggml CPU 백엔드를 AArch64에 포팅하고 커널에 정적으로 링크했다. 정렬 메모리와 실험적 POSIX 스레드 호환 계층을 추가했다.
- USB에서 Whisper Tiny 모델과 16 kHz 모노 signed 16-bit PCM을 읽어 한국어 추론을 실행하고, 결과를 UTF-8로 USB에 저장했다.
- 5초 PCM 단일 관측에서 8,720 ms, RTF 1.744를 기록했다. [원본 MK1 README](https://github.com/hiki-HSR/baremetal-whisper-pi5/blob/mk1/README.md)
