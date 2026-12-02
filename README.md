# Raspberry Pi 5 기반 베어메탈 Whisper STT

Raspberry Pi OS 없이 Raspberry Pi 5에서 Whisper Tiny를 실행하는 연구 프로젝트다. 소형 보드에서 음성 수집, 모델 로딩, 추론, 결과 전송까지 구현하고, 운영체제가 제공하는 스레드·메모리·파일 I/O 기능을 베어메탈 환경에서 어떻게 대체할 수 있는지 조사한다. 멀티코어 실험의 목표는 같은 베어메탈 실행기에서 물리 코어 수에 따른 계산 시간과 결과 일치성을 측정하는 것이다.

실기기 검증 기준은 [`mk3-v1.0`](https://github.com/hiki-HSR/baremetal-whisper-pi5/tree/mk3-v1.0)이다. Raspberry Pi 5에서 HDMI 초기화 로그, USB FAT 마운트, 상주 Whisper Tiny 모델, INMP441 녹음, 물리 4코어 추론, Windows GUI의 UART 양방향 제어, 한국어 인식 결과 전송 및 `READY` 복귀를 확인했다. USB PCM·WAV 추론과 최대 15초 자동 종료도 구현되어 있다. 각 기능의 실기기 시험 범위는 [검증 기록](mk3/TESTING.md)에 정리했다.

## 시스템 아키텍처

```mermaid
flowchart LR
    Host["Windows Python GUI"] <-->|"UART 115200 8N1 · 명령, 인식 결과, 계측"| Control
    Mic["INMP441 · Right Channel"] -->|"RP1 I2S0 · 16 kHz"| Buffer
    USB["USB FAT"] -->|"AUDIO.PCM / AUDIO.WAV"| Buffer
    USB -->|"TINY.BIN"| Model
    SD["SD FAT 부트 파티션"] -->|"Circle 커널"| Control
    subgraph Pi["Raspberry Pi 5 · Circle 베어메탈"]
        Control["녹음·추론 상태 제어"]
        Buffer["16 kHz 모노 버퍼"]
        Model["부팅당 한 번 로딩하는 모델·추론 상태"]
        Mel["Whisper 전처리 · 코어 0"]
        GGML["ggml CPU 그래프 · 코어 0–3"]
        Result["한국어 텍스트 · 추론 시간 · RTF"]
        Control -->|"녹음 시작·종료"| Buffer
        Buffer --> Mel
        Mel --> GGML
        Model --> GGML
        GGML --> Result --> Control
    end
    Control -->|"초기화 단계와 오류 · 디버그 이미지"| HDMI["HDMI"]
```

## 버전과 기술적 과제

| 버전 | 목표와 변경사항 | 근거 |
|---|---|---|
| MK1 | Circle·circle-stdlib 기반 부팅, Whisper/ggml AArch64 포팅과 정적 링크, USB 모델·PCM 로딩, 한국어 추론과 결과 저장 | [MK1 태그 문서](https://github.com/hiki-HSR/baremetal-whisper-pi5/blob/mk1/README.md) |
| MK2 | 협력형 스레드 실험 후 물리 워커로 전환. 하드웨어 카운터를 이용한 1·2·4코어 비교, 정확도 비교와 자동 벤치마크 | [프로파일링](docs/MK2_PROFILING.md) · [자동 벤치마크](mk2-08e-2/FINAL_REPORT.md) |
| MK3 | INMP441 I2S 수집, UART 제어와 Windows GUI, 상주 모델, 추론 후 `READY` 복귀, HDMI 디버그 경로 | [구현·빌드](mk3/README.md) · [성공 로그](mk3/TESTING.md) |
| MK4 | MK3 기준점에서 향후 성능 최적화와 측정 재현성을 검토할 예정. 구현 및 실측 결과는 아직 없다. | [변경 이력](CHANGELOG.md#mk4--계획) |

- **베어메탈 링크와 런타임.** AArch64 CPU 백엔드를 정적으로 링크하고, 정렬 메모리 할당과 POSIX 스레드 호환 코드를 적용했다. MK2의 보조 코어 경로는 검증된 ggml 작업 범위로 제한한다. [MK1 소스](ggml-build/) · [MK2 구현 보고](mk2-08e/REPORT.md)
- **물리 코어 간 동기화.** PSCI로 보조 코어를 시작하고 MPIDR로 물리 코어 ID를 확인한다. 그래프 명령과 완료 세대를 release/acquire로 게시하고, 활성 코어가 반환한 뒤 작업 메모리를 재사용한다. [워커 구현](mk2-08d-4/workers.cpp) · [검증 보고](mk2-08e-2/FINAL_REPORT.md)
- **반복 추론의 메모리 부족.** MK2 자동 벤치마크 초기에 상태를 매회 다시 할당하면서 두 번째 회차에 OOM이 발생했다. v2는 모델·상태·스케줄러와 주요 버퍼의 용량을 유지하고 회차별 내용과 계측값을 초기화해 9회를 완료했다. [실패와 개선 기록](mk2-08e-2/FINAL_REPORT.md)
- **입력 신호와 부팅 진단.** MK3는 I2S 오른쪽 슬롯을 사용하고, 디버그 버전은 HDMI 프레임버퍼와 단계별 상태 출력을 사용한다. 초기 UART 무출력은 USB-TTL과 Pi의 TX/RX 교차 연결로 해결했다. 마이크 무신호도 해소됐으며, 당시 무신호의 직접 원인은 기록으로 특정되지 않았다. [실기기 기록](mk3/TESTING.md)

## 하드웨어 및 개발 환경

| 구분 | 구성 |
|---|---|
| 대상 | Raspberry Pi 5, Cortex-A76 AArch64, microSD 부트 파티션, FAT USB 저장장치 |
| 오디오 및 제어 | INMP441, 3.3 V 로직 USB-TTL, Windows 노트북, HDMI 모니터(디버그 검증) |
| 교차 빌드 | WSL/Linux x86-64, Arm GNU Toolchain 15.2.Rel1 (`aarch64-none-elf-`), GNU Make, CMake, Ninja, Python 3, ripgrep, patch |
| 프레임워크 | Circle 51.1.1 `7a81e1b480fe7d19fc1fc695b89bff0a0848f44b`, circle-stdlib `4fbab627a86f2bfba1697c1b4d3f310c48be27aa`, `STDLIB_SUPPORT=4` |
| 추론 | whisper.cpp/ggml `664c62f7a6668b511c280a58d35ccf3d71ebb637`, 다국어 Whisper Tiny, CPU backend, 한국어 `ko` |
| 호스트 | Windows Python 3, Tkinter, pySerial |

## 빌드 및 실행

1. [MK3 빌드 절차](mk3/README.md#wsl-빌드)에 따라 고정 버전의 외부 소스와 `aarch64-none-elf-` 도구를 설치하고 Circle stdlib을 구성한다.
2. 저장소 루트에서 실행한다. 스크립트는 MK2 소스와 패치를 복제한 독립 작업 디렉터리에서 빌드한다.

```bash
export PATH="$PWD/.mk2-deps/arm-gnu-toolchain-15.2.rel1-x86_64-aarch64-none-elf/bin:$PATH"
export CIRCLE_STDLIB_ROOT="$PWD/.mk2-deps/circle-stdlib"
export WHISPER_ROOT="$PWD/.mk2-deps/whisper.cpp"
JOBS=8 ./mk3/build.sh debug
```

3. 빌드 로그의 `Build output` 디렉터리에 생성된 `kernel_2712_mk3_debug.img`를 SD의 FAT 부트 파티션에 복사한다. 실기기 검증에 쓰인 원본의 크기는 **2,057,528 bytes**, SHA-256은 `31aa2c8aa5371dc0936653f57a8f1b14e220a6c29e2d9141ceae3f22bd237c9f`다. 원본과 재빌드 결과의 동일성은 체크섬으로 별도 확인한다.
4. 검증된 Pi 5 부트 구성을 사용한다. `bcm2712-rpi-5-b.dtb`, `overlays/bcm2712d0.dtbo` 및 기존 부트 파일을 보존하고 `config.txt`에서 Pi 5에 아래 설정을 적용한다.

```ini
[pi5]
arm_64bit=1
kernel_address=0x80000
kernel=kernel_2712_mk3_debug.img
```

5. FAT USB 루트에 다국어 Tiny 모델을 `TINY.BIN`으로 둔다. 파일 추론용 `AUDIO.PCM`은 16 kHz 모노 signed 16-bit little-endian raw PCM, `AUDIO.WAV`는 같은 샘플 형식의 RIFF/WAVE PCM이다. 선택 입력 파일은 최대 15초다. [SD 복원, USB, 실기기 단계 안내](mk3/TESTING.md)

### GPIO 및 UART 배선

| 신호 | Pi 5 연결 | 물리 핀 |
|---|---|---:|
| INMP441 VDD | 3.3 V | 1 |
| INMP441 L/R | 3.3 V, Right Channel | 17 |
| INMP441 GND | GND | 39 |
| INMP441 SCK / WS / SD | GPIO18 / GPIO19 / GPIO20, RP1 ALT2 | 12 / 35 / 38 |
| USB-TTL RX | GPIO14, Pi TX, RP1 ALT4 | 8 |
| USB-TTL TX | GPIO15, Pi RX, RP1 ALT4 | 10 |
| USB-TTL GND | 공통 GND | 6 |

USB-TTL은 3.3 V 로직을 사용하고 어댑터 전원선은 연결하지 않는다. UART는 GPIO 헤더의 RP1 UART0 장치 번호 0, 115200 8N1이다. [Circle Pi 5 UART](https://circle-rpi.readthedocs.io/en/51.1/appendices/raspberry-pi-5.html) · [INMP441 데이터시트](https://invensense.tdk.com/wp-content/uploads/2015/02/INMP441.pdf)

### Windows 제어

Windows PowerShell에서 [`uart_control.py`](mk3/uart_control.py)가 있는 폴더로 이동한다. `COM7`은 실제 포트 번호로 바꾼다. `READY`가 표시되면 창에 포커스를 두고 Space로 녹음을 시작하고 다시 눌러 종료한다.

```powershell
py -m pip install pyserial
py .\uart_control.py COM7
```

## 실측 성능과 해석

| 실험 | 입력 및 측정 횟수 | 코어 | 추론 시간 | RTF |
|---|---|---:|---:|---:|
| MK2 자동 벤치마크 v2 | 동일 5초 USB PCM, 코어당 3회 평균 | 1 | 5.615037 s | 1.123007 |
| MK2 자동 벤치마크 v2 | 동일 5초 USB PCM, 코어당 3회 평균 | 2 | 3.496295 s | 0.699259 |
| MK2 자동 벤치마크 v2 | 동일 5초 USB PCM, 코어당 3회 평균 | 4 | 2.136683 s | 0.427337 |
| MK3 실기기 | 5.160초 실시간 한국어 발화, 82,560 샘플, 1회 | 4 | 1.433040 s | 0.277 |

MK2는 단일 부팅에서 별도 워밍업 없이 총 9회를 실행했고, 모두 기준 텍스트와 일치했다. 모델 로딩은 29.589882초였다. MK3는 모델·상태 로딩 29.792270초, 인코더 1.185974초, 디코더 0.129292초를 기록했다. 추론 시간은 모델 로딩을 제외한 `whisper_full_with_state()` 구간이며, RTF는 추론 시간을 입력 길이로 나눈 값이다. MK2와 MK3는 입력 음성이 다르므로 버전 간 향상률을 산출하지 않는다. Raspberry Pi OS와의 비교에는 같은 모델·입력·계산 조건으로 측정한 대조 실험이 필요하다. [MK2 실험 보고서](mk2-08e-2/FINAL_REPORT.md) · [MK3 성공 로그](mk3/TESTING.md)

## 한계와 후속 검증

MK3 공개 기록은 한 건의 실시간 한국어 발화에 대한 결과다. 다양한 발화의 인식 정확도, 15초 자동 종료, 장시간 반복과 힙 추세, 최종 이미지의 USB WAV·PCM 회귀, HDMI 미연결 부팅은 별도 확인이 필요하다. 후속 연구는 입력 해시, 독립 부팅 반복, 전원·온도·클럭, 스레드 설정과 측정 경계를 고정한 실험부터 진행할 수 있다. MK4의 최적화는 계획 단계다.

## 사용 라이브러리와 라이선스

Circle·circle-stdlib은 GPL v3 전문을 제공하며, 저장소 내 일부 커널 파일에는 GPL v3 이상 헤더가 있다. whisper.cpp/ggml은 MIT, LLVM libc++ 계열은 Apache 2.0 with LLVM Exceptions, FatFs는 BSD 계열 고지를 사용한다. newlib과 libgloss는 구성 파일별 고지를 따른다. 외부 소스는 별도 체크아웃에서 빌드하며 해당 원문의 저작권·라이선스 고지를 보존한다. 저장소 전체, 모델 파일, 배포 바이너리의 적용 조건은 각각 확인해야 한다. [라이선스 및 배포 점검](docs/REPOSITORY_REVIEW.md#라이선스-및-빌드-호환성)

[변경 이력](CHANGELOG.md) · [저장소 구조와 정리 후보](docs/REPOSITORY_REVIEW.md)
