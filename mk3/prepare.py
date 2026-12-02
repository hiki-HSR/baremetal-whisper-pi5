"""Adapt the staged MK2 v2 sources to the live, headless entry point."""

import shutil
import sys
from pathlib import Path

stage, project = map(Path, sys.argv[1:])


def replace(name, old, new):
    path = stage / name
    source = path.read_text()
    if source.count(old) != 1:
        raise SystemExit(f"Unexpected MK2 base in {name}: {old}")
    path.write_text(source.replace(old, new, 1))


shutil.copyfile(project / "live.inc", stage / "benchmark.inc")
shutil.copyfile(project / "mic.h", stage / "mic.h")
replace("kernel.h", '#include "workers.h"', '#include "workers.h"\n#include "mic.h"')
replace("kernel.h", "public CStdlibAppStdio", "public CStdlibApp")
replace("kernel.h", "CPhysicalWorkers workers;", """CPhysicalWorkers workers;
    CSerialDevice mSerial;
    CConsole mConsole;
    CTimer mTimer;
    CLogger mLogger;
    CUSBHCIDevice mUSBHCI;
    FATFS mFileSystem{};
    LiveMic mic;""")
replace("kernel.cpp", 'CStdlibAppStdio("mk2-08d", "USB:")',
        'CStdlibApp("mk3"), mSerial(&mInterrupt, FALSE, 0), mConsole(&mNullDevice, &mSerial), mTimer(&mInterrupt),\n'
        '    mLogger(mOptions.GetLogLevel(), &mTimer), mUSBHCI(&mInterrupt, &mTimer, TRUE), mic(&mInterrupt)')
replace("kernel.cpp", """    if (!CStdlibAppScreen::Initialize())
    {
        return false;
    }""", r"""    if (!CStdlibApp::Initialize() || !mSerial.Initialize(115200))
        return false;

    mSerial.SetOptions(0);
    const auto bootMessage = [this](const auto &message) {
        mSerial.Write(message, sizeof message - 1);
    };
    bootMessage("@MK3 BOOT uart_ready\n");
    if (!mLogger.Initialize(&mSerial) || !mTimer.Initialize())
    {
        bootMessage("@MK3 FATAL logger_or_timer_init\n");
        return false;
    }
    bootMessage("@MK3 BOOT usb_init\n");""")
replace("kernel.cpp", '"USB initialization FAILED");',
        '"USB initialization FAILED");\n        bootMessage("@MK3 FATAL usb_init\\n");')
replace("kernel.cpp", '"USB filesystem mount FAILED");',
        '"USB filesystem mount FAILED");\n        bootMessage("@MK3 FATAL usb_mount\\n");')
replace("kernel.cpp", '    CGlueStdioInit(mConsole);',
        '    CGlueStdioInit(mConsole);\n    bootMessage("@MK3 BOOT usb_mounted_workers_init\\n");')
replace("kernel.cpp", '        mLogger.Write(GetKernelName(), LogError, "Physical worker initialization failed");',
        '        bootMessage("@MK3 FATAL workers_init\\n");\n'
        '        mLogger.Write(GetKernelName(), LogError, "Physical worker initialization failed");')
replace("build.sh", '"$project/journal.h" "$out/kernel/"',
        '"$project/journal.h" "$project/mic.h" "$out/kernel/"')
replace("build.sh", "lib/sched lib/input", "lib/sound lib/sched lib/input")
replace("build.sh", 'wc -c "$image"', 'cp "$image" "$out/kernel_2712_mk3.img"\nwc -c "$image"')
replace("Makefile", "LIBS := ", "LIBS := $(CIRCLEHOME)/lib/sound/libsound.a ")

# Allocate Tiny's maximum mel capacity up front, before differently sized clips.
replace("reuse-state.patch", "@@ -4415,6 +4417,39 @@", "@@ -4415,6 +4417,40 @@")
replace("reuse-state.patch", "+    state->mel_padding.reserve(padded);",
        "+    state->mel_padding.reserve(padded);\n"
        "+    state->mel.data.reserve((padded - WHISPER_N_FFT) / WHISPER_HOP_LENGTH * 80);")
replace("reuse-state.patch", "@@ -7352,8 +7387,7 @@", "@@ -7352,8 +7388,7 @@")
