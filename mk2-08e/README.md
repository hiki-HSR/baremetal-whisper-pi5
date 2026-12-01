# MK2-08E 반복 측정 및 코어 증거 수집

샘플 루트에서 `JOBS=8 ./mk2-08e/build.sh performance`와 `JOBS=8 ./mk2-08e/build.sh diagnostic`을 실행합니다. 기존 08D-4 소스를 출력 경로에 복사해 패치합니다. 빌드가 표시한 경로의 `kernel/kernel_2712.img`, `manifest.txt`, `build.log`를 보관합니다. 두 프로필은 같은 컴파일러·Cortex-A76 최적화·stdlib4 구성을 사용합니다. 성능 프로필은 노드·청크·배리어 관찰과 연산 인벤토리를 제외하며, ggml의 실제 동기화와 세대 완료 확인, 타임아웃, 런타임 진입 검사는 유지합니다.

## Pi 5 실기기 절차

1. 검증에 사용한 Pi 5 테스트 SD의 부트 파티션에 새 이미지 파일을 넣고, Pi 5 설정의 `kernel=`에 이미지 이름을 지정합니다. USB에는 동일한 `TINY.BIN`, 16 kHz signed 16-bit LE mono `AUDIO.PCM`, 67바이트 `D1CORE.TXT`를 둡니다. `ECORES.TXT`에 코어 수 `1`, `2`, `4` 중 하나를 기록합니다. 추론 옵션은 ko·greedy·전처리 1스레드입니다.
2. **진단 이미지**를 모드마다 부팅합니다. `ECORES.LOG`에서 MPIDR 기반 HW ID, 코어별 완료 그래프 수, 노드 방문, 비어 있지 않은 MUL_MAT 청크 수, 배리어 수, 마지막 활성 명령 및 완료 세대를 확인합니다. 활성 코어의 완료 그래프와 청크가 양수이고 마지막 두 세대가 같아야 합니다. 비활성 코어의 그래프·청크·세대는 0이어야 합니다. Core 0의 완료 세대는 자체 계산 함수 반환을 확인한 뒤 기록됩니다. 동기화 오류 0, 67바이트 일치, 정상 종료 로그와 원시 파일을 보관합니다.
3. **성능 이미지** 한 개의 SHA-256을 모든 실행에서 유지합니다. 동일 SD·USB·모델·PCM·클럭·전원·냉각 조건으로 매회 새로 부팅합니다. 순서는 `1/2/4 → 2/4/1 → 4/1/2`입니다. 시작 온도와 가능하면 스로틀 여부를 기록합니다.
4. 매 부팅 전 이전 `ERUN.CSV`와 `ECORE.TXT`를 보관 디렉터리로 옮깁니다. 실행 후 새 파일, 67바이트 비교 및 `MK2-08E STT FINISHED`를 확인합니다. 각 실행 폴더에 CSV, 결과 텍스트 및 화면 또는 UART 로그를 보관합니다. 실패도 기록하고 유효한 실행을 새 ID로 보충합니다. 진단 캡처는 성능 집계에서 분리합니다.

`ERUN.CSV`에는 코어·프로필·텍스트 일치·샘플 수와 마이크로초 단위의 모델·상태 초기화, `whisper_full()`, Encoder, Decoder가 기록됩니다. Encoder는 convolution·encoder·cross입니다. Decoder는 Whisper의 single-token·batch·prompt 디코드를 합산하며 샘플링과 mel은 제외합니다. RTF는 실제 추론 시간과 16 kHz 오디오 길이에서 계산합니다.

## CSV 집계

`runs-template.csv`를 `runs.csv`로 복사합니다. 캡처 경로는 인덱스 파일 기준입니다.

```sh
python3 mk2-08e/analyze.py --runs mk2-08e/runs.csv \
  --model /path/to/TINY.BIN --pcm /path/to/AUDIO.PCM --reference /path/to/D1CORE.TXT \
  --image /path/to/performance/kernel/kernel_2712.img \
  --manifest /path/to/performance/manifest.txt --output-dir mk2-08e/captures/summary
```

`verified-runs.csv`는 입력·결과·이미지 해시와 빌드 옵션을 기록합니다. `summary.csv`는 코어·지표별 평균, 최솟값, 최댓값, 표본 표준편차 및 1코어 평균 대비 시간 비율을 제공합니다. 각 부팅에 쓴 실제 이미지와 입력이 같았는지는 현장 기록과 해시 대조가 필요합니다.

[실험 보고서](REPORT.md) · [GitHub 후보 및 제외 목록](GITHUB.md)
