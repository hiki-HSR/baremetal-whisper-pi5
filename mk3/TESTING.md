# MK3 실기기 검증

## MK3 FINAL 실기기 성공 기록

시험 이미지는 `kernel_2712_mk3_debug.img` (2,057,528 bytes, SHA-256 `31aa2c8aa5371dc0936653f57a8f1b14e220a6c29e2d9141ceae3f22bd237c9f`)다. 초기 UART 무출력은 USB-TTL TX를 Pi RX(GPIO15), USB-TTL RX를 Pi TX(GPIO14)에 연결해 해결했다. 이전 마이크 무신호도 해소되었으며 아래 기록에서 실제 신호와 인식 결과를 확인했다.

```text
READY mic=1 load_us=29792270
CAPTURE samples=82560 peak24=1370077 reason=stop
안녕하세요. 은성인식 테스트입니다.
PERF samples=82560 cores=4 inference_us=1433040 encoder_us=1185974 decoder_us=129292 rtf_x1000=277 heap_low=322400320
READY mic=1 load_us=29792270
```

검증된 경로는 Pi 5 베어메탈 부팅, HDMI 초기화 로그, USB FAT 마운트, Whisper Tiny 로딩, 4코어 추론, INMP441 실시간 녹음, UART 양방향, Windows GUI, 한국어 결과 전송과 READY 복귀다.

이 시험 기록에는 15초 자동 종료, 장시간 반복 안정성 및 회차별 힙 추이, 최종 이미지의 USB WAV·PCM 회귀 실행, HDMI 미연결 부팅 결과가 포함되어 있지 않다. MK2와 MK3의 입력 음성이 다르므로 직접적인 성능 향상률은 확정하지 않는다.


## 부트 SD와 USB 준비

1. 검증된 MK2 SD를 보관하고 가능하면 복제한 테스트 SD를 사용한다. 같은 SD를 쓰는 경우 기존 `config.txt`를 `config.mk2.backup.txt`로 복사한다. 현재 `kernel=`이 가리키는 MK2 이미지와 부트 파일을 보존한다.
2. 새 이미지를 SD FAT 부트 파티션에 `kernel_2712_mk3_debug.img`라는 별도 이름으로 복사한다. 기존 MK2 이미지 파일명으로 복사하지 않는다. 기존 `bcm2712-rpi-5-b.dtb`, `overlays/bcm2712d0.dtbo`와 나머지 부트 파일을 유지한다.
3. 실제 Pi 5 부팅에 적용되는 `[pi5]` 블록 및 후속 설정을 확인한다. 기존 커널 선택 줄을 아래 내용으로 바꾸거나 해당 항목이 없으면 추가한다. 뒤쪽의 다른 `kernel=`이나 include가 선택을 다시 바꾸지 않게 확인한다.

```ini
[pi5]
arm_64bit=1
kernel_address=0x80000
kernel=kernel_2712_mk3.img
```

기존의 다른 SD 설정은 유지한다. GPIO14/15 UART와 I2S는 Circle이 초기화한다. MK2로 복귀할 때는 보관한 `config.txt`를 복원하거나 `kernel=` 값을 기록해 둔 MK2 파일명으로 복구한다. [Circle Pi 5 부트 요구 사항](https://circle-rpi.readthedocs.io/en/51.1/appendices/raspberry-pi-5.html)

4. Pi 전원을 켜기 전에 FAT USB를 연결한다.

| USB 루트 파일 | 필요한 경우 | 형식 |
|---|---|---|
| `TINY.BIN` | 모든 실행에 필수 | 기존 검증된 다국어 Whisper Tiny 모델 |
| `AUDIO.PCM` | USB PCM 버튼을 테스트할 때 | 16 kHz 모노 signed 16-bit LE raw PCM, 최대 15초 |
| `AUDIO.WAV` | USB WAV 버튼을 테스트할 때 | RIFF/WAVE PCM 형식 1, 16 kHz 모노 signed 16-bit LE, 최대 15초 |

## INMP441 Right Channel과 UART 배선

전원을 끈 상태에서 연결한다. USB-TTL은 3.3 V 로직을 사용하고 어댑터 전원선은 연결하지 않는다. INMP441 모듈의 SD에 풀다운이 필요한 경우 데이터시트는 100 kΩ을 제시한다. [INMP441 데이터시트](https://invensense.tdk.com/wp-content/uploads/2015/02/INMP441.pdf)

| 신호 | Pi 5 연결 | 물리 핀 |
|---|---|---:|
| INMP441 VDD | 3.3 V | 1 |
| INMP441 L/R | 3.3 V, Right Channel | 17 |
| INMP441 GND | GND | 39 |
| INMP441 SCK | GPIO18 | 12 |
| INMP441 WS | GPIO19 | 35 |
| INMP441 SD | GPIO20 | 38 |
| USB-TTL RX | GPIO14, Pi TX | 8 |
| USB-TTL TX | GPIO15, Pi RX | 10 |
| USB-TTL GND | GND | 6 |

## Windows 실행

Windows PowerShell에서 `uart_control.py`를 복사해 둔 폴더로 이동한 뒤 실행한다. 장치 관리자에 표시된 실제 COM 번호를 넣고, 포트를 연 다른 프로그램은 닫는다.

```powershell
py -m pip install pyserial
py .\uart_control.py COM5
```

## 확인 순서

1. **HDMI 없이 UART 부팅 확인.** Windows 창을 먼저 열고 Pi 전원을 켠다. `BOOT uart_ready` → `BOOT usb_init` → `BOOT usb_mounted_workers_init` → `LOADING` → `READY` 순서를 확인한다. Circle의 원시 로그 전체가 필요하면 제어창을 닫고 같은 COM 포트를 115200 8N1, 흐름 제어 없음으로 연 뒤 부팅한다. `FATAL usb_mount`이면 FAT USB와 마운트를, `FATAL model_or_state`이면 모델 파일을 확인한다.
2. **기존 입력으로 기준 확인.** 검증된 `AUDIO.PCM`을 USB PCM 버튼으로 먼저 실행한다. WAV를 준비했다면 USB WAV 버튼도 누른다. 예상 한국어 결과와 `PERF`의 `cores=4`, 추론 시간, RTF, 마지막 `READY`를 확인한다.
3. **Right Channel 녹음 확인.** `READY mic=1`은 I2S 드라이버가 동작 중이라는 뜻이다. 창에 포커스를 둔 상태에서 Space를 눌러 3초 정도 말하고 Space로 종료한다. `CAPTURE reason=stop`, 약 48,000 샘플, 발화에 반응하는 `peak24`, 한국어 결과를 확인한다. 샘플이 없거나 `peak24`가 0이면 먼저 L/R의 3.3 V와 GPIO20 연결을 확인한다. 계측기가 있으면 GPIO18에서 약 1.024 MHz, GPIO19에서 약 16 kHz를 확인한다.
4. **15초 자동 종료 확인.** Space를 한 번만 누른다. `CAPTURE reason=limit`와 최대 240,000 샘플, 추론 완료 후 `READY` 복귀를 확인한다.
5. **반복 실행 확인.** 1초·5초·15초 녹음과 USB 입력을 번갈아 실행한다. 여러 회차에서 `load_us` 값이 유지되는지, 초기 할당이 끝난 뒤 `heap_low`가 지속적으로 줄어드는지, `READY` 복귀가 누락되는지 기록한다. 이후 실제 전시 시간 동안 같은 절차를 반복한다.

UART 원시 명령은 `S` 시작, `E` 종료, `?` 상태, `W` WAV, `P` PCM이다. 응답은 `@MK3 ` 접두어가 붙은 UTF-8 줄이다.

## HDMI 디버그 이미지

같은 SD·전원·USB·설정에서 MK2 재현 이미지가 부팅되고 기존 MK3가 HDMI와 COM7 모두 무응답이었다는 실기기 결과를 기준으로 한다.

- MK2의 `kernel.h`는 `CStdlibAppStdio`를 상속한다. `kernel.cpp`는 `CStdlibAppScreen::Initialize()`에서 인터럽트, 프레임버퍼, 기본 UART, 로거·타이머를 시작한 뒤 USB, FAT, 콘솔, 물리 워커를 초기화한다. Pi 5에서 MK2의 기본 UART는 전용 커넥터의 장치 번호 10이다.
- 기존 MK3의 생성 경로는 `CStdlibApp`을 직접 상속한다. 프레임버퍼를 생성하지 않으며, 첫 상태 메시지보다 먼저 RP1 I2S 마이크 객체를 생성한다. Circle의 마이크 생성자는 GPIO와 DMA 자원을 설정하며, 첫 RP1 DMA 인스턴스는 생성 중 IRQ를 연결하고 DMA 컨트롤러를 리셋한다. 따라서 검은 화면만으로 부팅 실패는 판정할 수 없으며, 기존 로그가 나오기 전 중단 지점도 실기기에서 특정되지 않았다.
- 디버그 이미지는 MK2와 같은 `CScreenDevice` 및 화면 크기 옵션으로 프레임버퍼를 초기화한다. HDMI와 RP1 PL011 UART0(GPIO14/15 ALT4, 115200 8N1)에 상태를 보낸다. 마이크 객체 생성과 DMA 시작은 화면에 I2S 시작 단계가 표시된 뒤 진행한다. Right Channel, UART 제어, 4코어 추론과 WAV/PCM 입력은 공통 MK3 코드를 사용한다.

`./mk3/build.sh debug`로 생성한 `kernel_2712_mk3_debug.img`를 SD 부트 파티션에 별도 이름으로 복사한다. 기존 MK2와 MK3 이미지를 보관하고 Pi 5 설정의 커널 선택 줄만 `kernel=kernel_2712_mk3_debug.img`로 바꾼다. HDMI를 연결하고 Windows 제어창을 다음처럼 연 뒤 부팅한다.

```powershell
py .\uart_control.py COM7
```

HDMI에서 커널 진입 → 화면 → UART → USB → FAT → 멀티코어 → 모델 → I2S → READY 순서의 `[START]` 및 `[OK]`를 확인한다. 화면 초기화 전의 진입·화면 메시지는 최초 표시 가능 시점에 출력된다. 화면 초기화가 실패하면 그 오류를 사용 가능한 UART에 표시한다. `[FAIL]`이 나오면 문구를 기록하고, 진행이 멈추면 마지막으로 표시된 `[START]` 또는 `[OK]`를 기록한다. `READY (USB audio only)`에서는 USB 입력 버튼으로 추론을 확인할 수 있다.
