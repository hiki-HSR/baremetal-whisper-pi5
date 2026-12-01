# MK2-08D-1 / 08D-2 — Whisper Tiny 1코어 기준 이미지

`JOBS=8 ./mk2-08d/build.sh`를 Whisper 샘플 경로에서 실행합니다. 구성된 Circle stdlib4와 AArch64 bare-metal GNU 도구가 필요합니다. `CIRCLE_STDLIB_ROOT`와 `WHISPER_ROOT`로 입력 위치를 지정할 수 있습니다. Whisper/ggml 커밋 `664c62f7a6668b511c280a58d35ccf3d71ebb637`을 추출하고 08B/C 방식으로 복제한 Circle과 newlib glue를 사용합니다. `out/build.*/`에 빌드 로그, 심볼 목록, ELF, 이미지, 맵, 디스어셈블리를 저장합니다.

## Pi 5 실행

1. 08C가 부팅된 테스트용 SD에 `kernel/kernel_2712.img`를 별도 이름으로 복사하고, Pi 5에 적용되는 `config.txt`의 `kernel=`에 그 이름을 지정합니다.
2. 기존과 동일한 `TINY.BIN`과 16 kHz signed 16-bit little-endian mono `AUDIO.PCM`을 USB에 넣습니다. 안정 커널에서 **같은 모델과 PCM**으로 만든 `result.txt`도 두면 바이트 단위로 비교합니다.
3. HDMI에서 `GGML cores: 1 (HW=0)`, `Inference`, `RTF x1000`, Whisper 내부 `encode time`, `CPU graphs`를 기록합니다. Encoder 시간은 convolution·encoder·cross를 포함하고 누적 시간과 실행 횟수를 출력합니다. 외부 타이머는 모델 로딩과 결과 저장을 제외하며, 연산 계측 비용은 포함합니다.
4. `D1CORE.TXT`에 저장된 한국어 결과를 확인합니다. 기준 파일이 있으면 `[COMPARE] Text identical`이 일치 조건입니다. 기준 파일이 없으면 안정 커널의 결과를 별도로 확보해 비교합니다. `D1OPS.TXT`에는 추론 그래프 진입 수, 연산별 입출력 dtype·unary 종류·fusion 여부·호출 수가 남습니다. `Operation audit overflow: 0`과 `Whisper status: 0`을 확인합니다.

## 08D-1 호환성 점검

| 구간 | 확인된 소스 경로 | 08D-3 전 검증 |
|---|---|---|
| Convolution | `ggml_conv_1d_ph`는 IM2COL, reshape, MUL_MAT, permute, CONT로 구성됩니다. IM2COL은 F16/F32별 분기를 가지며 MUL_MAT는 scratch 입력 변환과 청크 분배를 수행할 수 있습니다. | 실제 conv 타입과 텐서 형태를 확인하고 08C의 고정 행렬 범위를 넘어서는 scratch·작업 분할을 검증합니다. |
| Encoder·decoder·cross | NORM, ADD, MUL, SCALE, GELU, GET_ROWS, 복사·캐스팅, view/reshape/permute/transpose를 사용합니다. view류는 그래프 실행기가 건너뛰며 복사 계열은 dtype 및 stride에 따라 분기합니다. KV cache view 쓰기는 공유 메모리에 반영됩니다. | 정규화·활성화의 수치 예외 분기, KV view의 별칭과 쓰기 범위, 일반 softmax의 동기화를 검증합니다. |
| Attention | 현재 커밋은 CPU에서도 기본 flash attention을 활성화합니다. 타입과 형태에 따라 tiled, split-KV, vec 경로를 사용하며 내부 배리어와 워커별 scratch, reduction에 의존합니다. Flash Attention 경로는 expf·powf를 호출합니다. | 작업 버퍼 계획, reduction, libc 수학 함수의 오류 경로와 newlib errno를 확인합니다. raw 보조 코어에는 Circle 태스크의 TLS 설치가 없습니다. 이번 USB 목록은 타입 조합을 기록하며 텐서 형태나 커널 내부 분기까지 식별하지는 않습니다. |
| CPU backend·수명 | CPU 백엔드의 즉시 실행·계획 실행 경로가 `ggml_graph_compute`를 공유합니다. 그래프 계획은 실제 task 수에 맞춰 스레드 수를 줄일 수 있습니다. 일반 pool은 mutex/condvar와 join을, 08C는 코어별 반환 응답을 사용합니다. | 08C의 `use_ref` 강제, extra-buffer 우회, 고정 배리어 횟수, 단일 in-flight graph 전제를 일반 경로에 확대하기 전에 실제 plan과 dispatch를 일치시킵니다. 모든 워커 함수 반환 후에만 backend reset, 버퍼 재사용 또는 해제를 허용합니다. |
| 런타임·실패 | 계획·CPU 초기화·모델 I/O·scratch 확장은 Core 0에서 수행됩니다. ggml의 일반 치명적 어설션은 stdio를 호출합니다. C++ 가드 초기화, 예외와 newlib reentrancy는 raw 보조 코어에서 검증되지 않았습니다. | 워커 호출 경로별 TLS·errno·동적 할당·mutex/condvar 사용과 실패 전파를 확인합니다. 워커 종료가 확인되지 않으면 scratch를 해제하지 않습니다. |

08D-2는 기존 동기 CPU 백엔드를 기준으로 사용하며 진입점에서 HW Core 0, 계획 스레드 1개, 외부 pool 없음 조건을 검사합니다. Core 1~3은 08B/C와 같은 Circle 초기화 후 HW ID를 게시하고 대기합니다. Whisper 전처리도 `params.n_threads=1`을 유지합니다. 추론 반환 후에 Whisper 상태를 정리합니다.

설치된 newlib의 `__errno` 오브젝트는 공유 데이터 심볼 `_impure_ptr`를 참조합니다. 코어별 `TPIDR_EL0`를 설정하는 것만으로 이 newlib 상태가 분리되지는 않습니다. 08D-3에서는 해당 오류 경로를 보조 코어에서 피할 수 있는 조건을 검증하거나, 실험용 런타임에서 코어별 reentrancy를 제공해야 합니다.
