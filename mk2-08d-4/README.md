# MK2-08D-4 — Whisper Tiny 물리 4코어

`JOBS=8 ./mk2-08d-4/build.sh`를 샘플 디렉터리에서 실행합니다. 입력은 08D-3과 같은 Whisper/ggml 커밋, AArch64 GNU 도구, Circle stdlib4 설치입니다. 스크립트는 소스와 Circle 라이브러리를 전용 `out/build.*`에 구성하고 빌드 로그, 심볼 목록, 링크 맵, ELF와 이미지를 생성합니다.

## Pi 5 실행

1. 08D-3에서 부팅에 성공한 테스트 SD에 `kernel_2712_mk2_08d_4core.img`를 복사하고 Pi 5 설정의 `kernel=`에 해당 파일명을 지정합니다.
2. USB에 이전과 동일한 `TINY.BIN`, `AUDIO.PCM`, 67바이트 `D1CORE.TXT`를 넣습니다. D1CORE.TXT가 없으면 동일 입력으로 만든 기존 `result.txt`를 사용합니다.
3. Core 0~3의 HW ID와 코어별 `graphs`, `node visits`, `matmul chunks`, `barrier phases`를 확인합니다. 모든 코어의 행렬곱 청크가 양수이고 `Synchronization errors: 0`이어야 합니다.
4. 결과는 `D4CORE.TXT`, 연산·타입과 코어별 계측은 `D4OPS.TXT`에 기록합니다. 모든 워커 종료와 USB 저장, `[COMPARE] Text identical (67 bytes)`를 확인하면 `MK2-08D-4 STT FINISHED`가 표시됩니다.

`Model and state loading`은 Whisper 모델·상태 초기화의 하드웨어 타이머 시간입니다. `Inference`는 모델 초기화와 파일 저장을 제외한 `whisper_full()` 시간입니다. Encoder는 convolution·encoder·cross의 Whisper 내부 집계이고, `RTF x1000`은 오디오 길이로 정규화한 추론 시간입니다. 동일 SD·USB·클럭 조건에서 기존 1코어 **6,352 / 5,727.83 ms**, 2코어 **3,590 / 2,982.04 ms**의 전체 / Encoder와 비교합니다. 계측 시간은 각 측정값에 포함됩니다.

## 동기화 및 검증 범위

- Whisper는 기존 ko·greedy 및 전처리 1스레드를 유지합니다. ggml은 최대 4개를 요청하고 실제 계획의 1~4개 수만큼 Core 0부터 연속으로 배정합니다. 각 배리어는 그 계획의 활성 코어마다 노드 및 단계 일치를 확인합니다. 순차 그래프 사이에서 워커는 더 작은 계획으로 인한 세대 건너뜀을 허용하고 이전 세대로 돌아가는 명령을 거부합니다.
- Core 0은 활성 보조 워커 모두에서 정확한 완료 세대를 획득한 뒤에만 pool을 분리합니다. 보조 워커의 완료는 ggml 함수가 반환한 뒤 공개합니다. 08D-3과 같은 연산·타입 제한을 유지하고 지원하지 않는 그래프는 Core 0에서 진단합니다.
- Flash Attention의 tiled/split-KV 및 기타 연산의 작업 크기는 ggml이 실제 계획으로 계산합니다. 4코어에서 split-KV 부분합 순서가 달라질 수 있습니다. 실제 오디오에서 수치 차이가 텍스트에 영향을 주는지는 실기기 비교로 확인해야 합니다.
- Core 1~3은 각자 캐시라인에 정렬된 errno 저장소를 사용하고 시작 시 네 주소가 모두 다름을 확인합니다. Core 0은 기존 newlib 주소를 사용합니다. 보조 워커는 Circle 태스크 TLS·pthread·condition variable 경로를 사용하지 않습니다. 기존 힙·C++ 예외 할당·정적 초기화 가드·ggml 로깅 차단은 세 보조 코어에 동일하게 적용합니다.
- 기존 2초 준비·종료, 10초 배리어·완료 대기 제한을 유지합니다. 치명적 오류에서는 각 코어의 노드, 배리어 단계, 명령 세대와 완료 세대를 출력하고 버퍼를 보존합니다. Core 0이 개별 커널 내부나 하드웨어 예외에서 멈추면 독립 워치독 없이 로그를 보장할 수 없습니다.
