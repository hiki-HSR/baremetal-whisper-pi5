# MK3 · Pi 5 UART 음성 인식

MK3는 MK2-08E-2 v2의 모델·상태 재사용과 물리 4코어 ggml 디스패치를 이어받는다. Whisper는 다국어 Tiny 모델, 한국어, greedy, 전처리 1스레드로 동작한다. 기록·파일 입력이 같은 16 kHz 모노 버퍼를 사용한다. 마이크 슬롯은 24비트 오른쪽 채널(L/R을 3.3 V에 연결)이며 소프트웨어 이득은 8배다. HDMI와 USB 키보드 없이 동작하도록 UART에 로그와 결과를 출력한다.

## MK3 FINAL · v1.0

실기기에서 성공한 최종 이미지는 HDMI·UART 디버그 빌드의 **`kernel_2712_mk3_debug.img`**다. 크기는 **2,057,528 bytes**, SHA-256은 `31aa2c8aa5371dc0936653f57a8f1b14e220a6c29e2d9141ceae3f22bd237c9f`다. 이 값은 실기기 시험용으로 전달한 이미지와 동일한 보존본에 해당한다. 빌드 명령은 소스 검증이나 재생성에 사용할 수 있으며, 실기기에서 실행한 바이너리는 별도로 보관한다.

### 아키텍처와 검증 범위

Pi 5가 Circle 베어메탈 커널을 부팅하면 HDMI와 UART로 초기화 상태를 표시한다. USB FAT를 마운트해 `TINY.BIN`의 다국어 Whisper Tiny 모델과 추론 상태를 부팅당 한 번 생성한다. RP1 I2S가 INMP441 오른쪽 채널을 16 kHz로 받아 모노 버퍼에 넣는다. Whisper 전처리는 코어 0에서 처리하고 ggml 그래프는 MK2에서 이어받은 물리 4코어 실행기로 처리한다. Windows GUI는 115200 8N1 UART로 녹음을 시작·종료하고 한국어 텍스트와 성능 계측을 받는다.

실기기에서 HDMI 출력, USB FAT, 모델 로딩, INMP441 녹음, Windows GUI, UART 양방향, 한국어 인식 및 4코어 추론 후 READY 복귀를 확인했다. 15초 자동 종료 및 USB 입력 경로도 구현되어 있으며 최종 이미지의 해당 실기기 시험 상태는 [TESTING.md](TESTING.md)에 정리했다.

### 실측 성능

| 항목 | 단일 실기기 측정 |
|---|---:|
| 모델·상태 로딩 | 29.792270 s |
| 녹음 | 82,560 샘플, 5.160 s |
| 추론 전체 | 1.433040 s |
| 인코더 | 1.185974 s |
| 디코더 | 0.129292 s |
| RTF | 0.277 |
| 추론 후 low heap 연속 미할당 영역 | 322,400,320 bytes |

입력은 MK3에서 실시간 수집한 한국어 발화다. MK2와 MK3의 입력 음성이 다르므로 이 측정으로 두 버전의 직접적인 성능 향상률을 확정하지 않는다.

## WSL 빌드

필요한 도구는 GNU Arm Embedded 15.2.Rel1의 `aarch64-none-elf-`, GNU Make, Python 3, ripgrep, patch, CMake 및 Ninja다. MK2에 사용된 Circle stdlib 커밋은 저장소에 기록되어 있지 않다. 아래 구성은 같은 Circle 버전인 51.1.1을 가리키는 stdlib 커밋을 사용한다.

```bash
cd ~/baremetal-whisper-pi5
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build bison flex texinfo ripgrep git curl xz-utils
mkdir -p .mk2-deps
git clone https://github.com/smuehlst/circle-stdlib.git .mk2-deps/circle-stdlib
git -C .mk2-deps/circle-stdlib switch --detach 4fbab627a86f2bfba1697c1b4d3f310c48be27aa
git -C .mk2-deps/circle-stdlib submodule update --init --recursive
git clone https://github.com/ggml-org/whisper.cpp.git .mk2-deps/whisper.cpp
git -C .mk2-deps/whisper.cpp switch --detach 664c62f7a6668b511c280a58d35ccf3d71ebb637
curl -fL https://developer.arm.com/-/media/Files/downloads/gnu/15.2.rel1/binrel/arm-gnu-toolchain-15.2.rel1-x86_64-aarch64-none-elf.tar.xz -o .mk2-deps/arm-gnu.tar.xz
tar -xf .mk2-deps/arm-gnu.tar.xz -C .mk2-deps
export PATH="$PWD/.mk2-deps/arm-gnu-toolchain-15.2.rel1-x86_64-aarch64-none-elf/bin:$PATH"
export CIRCLE_STDLIB_ROOT="$PWD/.mk2-deps/circle-stdlib"
export WHISPER_ROOT="$PWD/.mk2-deps/whisper.cpp"
(cd "$CIRCLE_STDLIB_ROOT" && ./configure -r 5 -p aarch64-none-elf- --libcxx --kernel-max-size 16 && CMAKE_BUILD_PARALLEL_LEVEL=8 make -j8)
JOBS=8 ./mk2-08e-2/build.sh
JOBS=8 ./mk3/build.sh debug
```

이미 내려받은 의존성이 있으면 해당 clone과 다운로드 단계를 건너뛴다. 원본 MK2 커널 및 자산은 기존 성공 SD·USB에서 별도로 보관한다. Git의 MK2 v2 검증 파일은 WAV 컨테이너에서 변환한 raw `AUDIO.PCM`이다. MK3는 `AUDIO.PCM`과 `AUDIO.WAV`를 모두 받는다.

## SD 적용 및 실기기 테스트

기존 MK2 이미지와 부트 파일을 보존하고, 테스트 SD의 부트 파티션에 최종 이미지를 복사한다. Pi 5에 적용되는 `config.txt`의 선택 줄을 `kernel=kernel_2712_mk3_debug.img`로 설정한다. FAT USB 루트에 `TINY.BIN`을 둔다.

| 신호 | Pi 5 GPIO 또는 전원 | 물리 핀 |
|---|---|---:|
| INMP441 SCK / WS / SD | GPIO18 / GPIO19 / GPIO20 | 12 / 35 / 38 |
| INMP441 VDD / L/R / GND | 3.3 V / 3.3 V(Right) / GND | 1 / 17 / 39 |
| 3.3 V USB-TTL RX / TX / GND | GPIO14(Pi TX) / GPIO15(Pi RX) / GND | 8 / 10 / 6 |

Windows PowerShell에서 복사한 `uart_control.py`가 있는 폴더를 열고 실행한다. `COM7`은 성공 실기기에서 사용한 포트다. 창에 포커스를 두고 Space로 녹음을 시작하고 다시 눌러 종료한다.

```powershell
py -m pip install pyserial
py .\uart_control.py COM7
```

[실기기 테스트 안내](TESTING.md)에 SD 롤백, 전체 설정, 배선 및 단계별 판정 기준이 있다.

## Pi 5 드라이버

- Circle 51.1.1 (`7a81e1b480fe7d19fc1fc695b89bff0a0848f44b`)의 `CI2SSoundBaseDevice`는 `RASPPI >= 5`에서 RP1 구현을 선택한다. MK3의 `LiveMic`는 RX-only, master, 16 kHz, DMA 블록당 256워드로 구성한다. GPIO18/19/20의 RP1 ALT2는 각각 SCK 출력, WS 출력, DIN 입력이다. I2S0 기준 주소는 `0x1F000A0000`이다. `CCR +0x010`에 `0x10`을 기록해 64 BCLK/프레임을 설정하고, PLLAudio로 1.024 MHz BCLK를 생성한다. `RCR(0) +0x030`에는 24비트 수신값 `0x04`를 쓰고, `RFCR(0)`·`RER(0)`·`RXFFR`·`IER`·`IRER`로 FIFO와 수신부를 켠다. `DMACR +0x200`으로 RX DMA를 허용하고 `RXDMA +0x1C0`의 좌우 인터리브 데이터를 RP1 순환 DMA로 받아 `PutChunk()`에서 오른쪽 워드를 추출한다. [Circle I2S](https://circle-rpi.readthedocs.io/en/51.1/devices/audio-devices.html) · [Circle RP1 I2S 드라이버](https://github.com/rsta2/circle/blob/7a81e1b480fe7d19fc1fc695b89bff0a0848f44b/lib/sound/i2ssoundbasedevice-rp1.cpp) · [INMP441 데이터시트](https://invensense.tdk.com/wp-content/uploads/2015/02/INMP441.pdf)
- `CSerialDevice(&mInterrupt, FALSE, 0)`은 RP1 PL011 UART0(`ttyS1`, 기준 주소 `0x1F00030000`)를 선택한다. GPIO14 TX와 GPIO15 RX는 RP1 ALT4다. 드라이버는 50 MHz 기준으로 `IBRD/FBRD`(`+0x24/+0x28`)를 설정하고, `LCRH +0x2C`에서 8N1·FIFO를 설정한다. `IMSC +0x38`과 `RP1_IRQ_UART0`으로 수신 인터럽트를 활성화하고, `CR +0x30`에서 TX/RX를 켠다. `DR +0x00`와 `FR +0x18`로 FIFO 데이터와 상태를 처리한다. [Circle Pi 5 UART](https://circle-rpi.readthedocs.io/en/51.1/appendices/raspberry-pi-5.html) · [Circle UART 드라이버](https://github.com/rsta2/circle/blob/7a81e1b480fe7d19fc1fc695b89bff0a0848f44b/lib/serial.cpp)
- 헤드리스 빌드의 `CKernel`은 `CStdlibApp`을 사용한다. 인터럽트와 UART를 먼저 초기화하고, 로거를 UART로 연결한 뒤 USB 마운트, UART 콘솔 설정, 물리 워커 확인, 모델 로딩 순서로 진행한다. 화면 객체를 생성하거나 초기화하는 경로가 없다. `@MK3 BOOT uart_ready`는 UART 초기화가 끝난 뒤 모델 로딩 전에 나오는 첫 MK3 메시지다. 펌웨어나 UART 초기화 이전의 장애는 이 경로로 볼 수 없다.
