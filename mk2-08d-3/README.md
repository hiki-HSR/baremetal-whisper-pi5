# MK2-08D-3 — Whisper Tiny 물리 2코어 실험

## 빌드와 실기기 판정

샘플 디렉터리에서 `JOBS=8 ./mk2-08d-3/build.sh`를 실행합니다. 08D-2와 같은 Whisper/ggml 커밋, AArch64 GNU 도구, Circle stdlib4를 사용하며 새 `out/build.*`에 소스 복제본, 빌드 로그, ELF, 이미지, 심볼과 링크 맵을 둡니다.

1. 08D-2에서 부팅된 테스트 SD에 `kernel_2712_mk2_08d_2core.img`를 복사하고 Pi 5 설정의 `kernel=`에 복사한 파일명을 지정합니다.
2. USB에 검증에 쓴 `TINY.BIN`, `AUDIO.PCM`, 67바이트 `D1CORE.TXT`를 넣습니다. D1CORE.TXT가 없으면 동일 입력으로 만든 기존 `result.txt`를 사용합니다.
3. `Core 0 HW=0`, `Core 1 HW=1`, 두 코어의 양수 `matmul chunks`, `Synchronization errors: 0`을 확인합니다. 노드 방문 수는 그래프 실행기에 진입한 횟수이며, 실제 계산 참여는 비어 있지 않은 행렬곱 청크 수로 검사합니다.
4. 워커 종료 응답을 받은 뒤 USB에 `D2CORE.TXT`가 생성됩니다. `D2OPS.TXT`에는 연산·dtype 조합과 코어별 그래프, 노드, 청크, 배리어 통계가 들어갑니다. 마지막 `MK2-08D-3 STT FINISHED`는 오류 없는 추론과 워커 종료, 감사 기록 저장 및 67바이트 일치가 필요합니다. 기준 파일이 없거나 다른 결과가 나오면 최종 상태에 `VERIFICATION INCOMPLETE`를 표시합니다.

`Inference`는 `whisper_full()`만 측정합니다. Encoder는 convolution·encoder·cross의 합계입니다. 동일 모델·PCM·부트 설정의 08D-2 값(전체 6,352 ms, Encoder 5,727.83 ms, RTF 1.270)과 비교합니다. 두 빌드에 연산 계측이 있으며 2코어 빌드는 배리어 검사와 참여 계측도 포함합니다.

## 실행 및 오류 계약

- 전처리와 Whisper 디코딩 호출의 스레드 파라미터는 1입니다. CPU 백엔드에서만 최대 2를 요청하고, ggml이 실제 그래프 계획에서 산출한 1 또는 2를 실행에 사용합니다. Core 2·3은 대기합니다.
- Core 0이 그래프와 스택의 CPU plan을 고정된 pool에 연결한 뒤 release로 Core 1에 세대를 전달합니다. 양쪽은 같은 ggml 노드 실행기와 upstream 배리어를 실행합니다. 배리어 단계와 현재 노드 일치를 확인하고, Core 1이 워커 함수에서 반환한 세대까지 acquire한 후 pool을 분리합니다. Core 0 abort 콜백의 상태 및 리턴 코드를 유지합니다.
- 실제 Whisper 소스에서 확인한 연산과 F32/F16/I32 조합만 허용하고 나머지는 Core 0에서 실행 전에 진단합니다. 양자화 모델이나 다른 연산으로 만든 그래프는 추가 검증이 필요합니다. 원래 CPU의 Flash Attention 최적화 분기와 수치 옵션을 유지합니다. extra-buffer 백엔드는 이 빌드에서 제외됩니다.
- IM2COL은 코어별 입력 채널과 분리된 출력 위치를 사용합니다. 정규화·GELU는 기존 ggml의 행 분할을 사용합니다. KV CPY/CONT는 upstream 복사와 타입 변환을 사용하고 다음 노드 전에 배리어가 적용됩니다. Flash Attention은 기존 계획의 tiled/split-KV 최댓값과 캐시라인 패딩을 사용합니다. split-KV는 코어별 partial을 쓰고 내부 배리어 다음에 헤드별로 reduce합니다. 모델의 실제 크기·값에서의 정확성은 이 이미지의 실기기 결과로 확인합니다.
- 링크에서 newlib `__errno`를 감쌉니다. Core 1에는 전용 errno 주소를 주고 Core 0은 기존 newlib의 errno를 씁니다. 부팅 시 주소가 다른지 검사합니다. 확인한 libm 호출 경로는 공유 _impure_ptr에 직접 접근하지 않고 해당 errno 진입점을 통과합니다. 이 변경은 범용 newlib reentrancy 제공과 별개입니다.
- Core 1은 pthread/libc++ 워커 생성, mutex/condvar, C++ 태스크 TLS를 사용하지 않습니다. 힙·C++ 예외 할당·정적 초기화 가드 진입 및 ggml 로그·어설션은 진단 후 정지시킵니다. 지원 연산의 경로별 안전성은 실기기에서 확인해야 합니다.
- 워커 준비 및 종료 대기에는 2초, 그래프 완료 및 내부 배리어 대기에는 10초 제한을 둡니다. 타임아웃은 코어·세대·노드·배리어 단계를 기록하고 그래프와 scratch를 보존한 채 정지합니다. Core 0이 개별 연산 내부 또는 하드웨어 예외에서 진행을 잃는 경우에는 Core 0의 진단 출력을 보장할 수 없습니다. 독립 watchdog은 사용하지 않습니다.
