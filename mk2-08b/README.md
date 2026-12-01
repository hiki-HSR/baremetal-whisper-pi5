# MK2-08B Pi 5 멀티코어 테스트

`./mk2-08b/build.sh`를 기존 Whisper 샘플 디렉터리에서 실행합니다. 구성된 Circle stdlib4 트리, 해당 트리의 newlib 빌드 설정 및 설치 라이브러리, PATH에 등록된 AArch64 bare-metal GNU 도구가 필요합니다. `CIRCLE_STDLIB_ROOT`로 Circle stdlib 경로를, `JOBS`로 라이브러리 빌드 병렬도를 지정할 수 있습니다.

빌드마다 `out/build.*`에 Circle 복제본, 새 라이브러리, 커널 이미지와 ELF, 링크 맵, 디스어셈블리, 심볼 목록과 `build.log`를 저장합니다. 로컬 Circle 복제본의 C/C++ 및 시작 어셈블리 컴파일에는 모두 `STDLIB_SUPPORT=4`와 `ARM_ALLOW_MULTI_CORE`를 적용합니다. `CSpinLock` 레이아웃에 의존하는 newlib glue 멤버는 설치 아카이브의 사본에서 교체합니다. libc++·libc++abi·newlib 본체는 구성된 설치 경로에서 읽습니다. 이 커널의 libc++ 스케줄러 의존성은 링크에 포함되며, 보조 코어 작업은 별도의 고정 슬롯에서 실행합니다.

## Pi 5 실행

1. MK2-07D가 부팅된 Pi 5용 SD 부트 구성을 테스트용 SD에 준비합니다.
2. 해당 SD의 부트 파티션에 이 빌드의 `kernel/kernel_2712.img`를 넣습니다. 기존 커널을 보존하려면 다른 이름으로 복사하고 SD의 기존 `config.txt`에서 적용되는 Pi 5 설정의 `kernel=`에 그 파일명을 지정합니다.
3. HDMI 화면이나 115200 baud UART에서 로그를 확인합니다. 실기기 통과 로그는 Core 0~3의 `ready HW=0…3`, 모드 `1 → 2 → 4 → 2 → 1` 각각의 `Iterations: 100` 및 `Result: PASS`, 모든 오류 카운터 0, 마지막 `MK2-08B ALL TESTS PASS`입니다. 화면에서 앞부분이 스크롤되면 UART에서 전체 로그를 확인합니다. 실패 시 코어·세대·구간 진단과 마지막 FAIL을 기록합니다.

비활성 코어도 해당 세대를 수신했다는 완료 응답을 쓰며, 계산 횟수와 배리어 도착 세대가 갱신되지 않아야 합니다. 활성 코어는 배리어에서 각 코어의 첫 단계 체크섬 공개를 기다린 뒤 그 값을 모두 읽어 두 번째 체크섬을 계산합니다. Core 0이 결과와 FP16 레인 검사 상태를 확인합니다. 모드 전환은 이전 세대의 모든 완료 응답을 수집한 뒤 시작합니다. 마지막 성공 판정에는 보조 코어 세 개의 종료 응답이 필요합니다.
