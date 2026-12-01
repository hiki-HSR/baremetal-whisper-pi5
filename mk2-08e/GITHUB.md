# GitHub 업로드 후보 검토

기준 브랜치는 `mk2`입니다. 아래 목록은 스테이징 범위입니다. Git 인덱스에는 여기에 명시된 파일만 추가합니다.

| 경로 | 추가 후보 파일 |
|---|---|
| 루트 | `.gitignore` 변경 |
| `mk2-08b/` | `.gitignore`, `Makefile`, `README.md`, `build.sh`, `glue.mk`, `kernel.cpp`, `quiet-secondary.patch` |
| `mk2-08c/` | `.gitignore`, `Makefile`, `README.md`, `bridge.h`, `build-ggml.sh`, `build.sh`, `ggml-circle.patch`, `kernel.cpp` |
| `mk2-08d/` | `.gitignore`, `Makefile`, `README.md`, `build-ggml.sh`, `build.sh`, `ggml-baseline.patch`, `kernel.cpp`, `kernel.h`, `main.cpp` |
| `mk2-08d-3/`, `mk2-08d-4/` | 각 `.gitignore`, `Makefile`, `README.md`, `bridge.h`, `build-ggml.sh`, `build.sh`, 해당 `ggml-2core.patch` 또는 `ggml-4core.patch`, `kernel.cpp`, `kernel.h`, `main.cpp`, `runtime.cpp`, `workers.cpp`, `workers.h` |
| `mk2-08e/` | `.gitignore`, `README.md`, `REPORT.md`, `GITHUB.md`, `build.sh`, `experiment.patch`, `ggml-measurement.patch`, `whisper-timings.patch`, `runs-template.csv`, `analyze.py` |

이미 추적 중인 `ggml-build/circle-memory.c`, `circle-pthread.cpp`, `ggml-backend-reg-circle.cpp`는 재현 빌드의 입력입니다. 외부 Whisper/ggml 체크아웃과 Circle 설치는 별도로 제공합니다.

## 제외 대상

- 모든 단계의 `out/`, `captures/`, 원시 UART 로그, USB 결과 및 실측 CSV
- `TINY.BIN`, 양자화 모델, `AUDIO.PCM`, WAV 등 입력 자산
- IMG·ELF·오브젝트·라이브러리·복제 의존성 및 대용량 중간 산출물
- `backup/`, 기존 로컬 안정 이미지, 스크립트 백업, 생성 버전 헤더, 임시 atomic 테스트와 심볼 목록
- 기존 미추적 `09-usb-std/`와 루트 `README`
