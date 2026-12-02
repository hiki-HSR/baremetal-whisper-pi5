"""Add HDMI boot diagnostics to the staged MK3 kernel only."""

import sys
from pathlib import Path

stage, project = map(Path, sys.argv[1:])


def replace(name, old, new):
    path = stage / name
    text = path.read_text()
    if text.count(old) != 1:
        raise SystemExit(f"Unexpected MK3 base in {name}: {old}")
    path.write_text(text.replace(old, new, 1))


replace("kernel.h", "class CKernel : public CStdlibApp", """class BootOutput final : public CDevice
{
public:
    int Write(const void *data, size_t size) override;
    CScreenDevice *screen = nullptr;
    CSerialDevice *serial = nullptr;
};

class CKernel : public CStdlibApp""")
replace("kernel.h", "    CSerialDevice mSerial;", """    void BootLine(const char *message);
    CScreenDevice mScreen;
    CSerialDevice mSerial;
    BootOutput bootOutput;""")
replace("kernel.h", "    LiveMic mic;\n", "")
replace("kernel.cpp", 'CStdlibApp("mk3"), mSerial(&mInterrupt, FALSE, 0), mConsole(&mNullDevice, &mSerial), mTimer(&mInterrupt),',
        'CStdlibApp("mk3-debug"), mScreen(mOptions.GetWidth(), mOptions.GetHeight()),\n'
        '    mSerial(&mInterrupt, FALSE, 0), mConsole(&mNullDevice, &bootOutput), mTimer(&mInterrupt),')
replace("kernel.cpp", 'mUSBHCI(&mInterrupt, &mTimer, TRUE), mic(&mInterrupt)', 'mUSBHCI(&mInterrupt, &mTimer, TRUE)')
# The baseline constructor blinks five times before Initialize. In diagnostics
# go straight to the framebuffer so a slow/stuck blink cannot hide the stages.
replace("kernel.cpp", "    mActLED.Blink(5); // show we are alive\n", "")
path = stage / "kernel.cpp"
source = path.read_text()
start = source.index("bool CKernel::Initialize")
end = source.index('#include "benchmark.inc"', start)
path.write_text(source[:start] + "#include <cstdio>\n#include <cstring>\n\n"
                + (project / "debug-init.inc").read_text() + "\n" + source[end:])

replace("benchmark.inc", '    Send(mSerial, "@MK3 LOADING\\n");',
        '    BootLine("[START] Whisper model loading (USB:/TINY.BIN)\\n@MK3 LOADING\\n");')
replace("benchmark.inc", '        Send(mSerial, "@MK3 FATAL timer\\n");',
        '        BootLine("[FAIL] Whisper model loading: counter frequency is zero\\n@MK3 FATAL timer\\n");')
replace("benchmark.inc", """    auto *state = model ? whisper_init_state(model) : nullptr;
    if (!state || whisper_model_n_mels(model) != 80 || !whisper_is_multilingual(model))
    {
        Send(mSerial, "@MK3 FATAL model_or_state\\n");
        return ShutdownHalt;
    }""", r"""    if (!model)
    {
        BootLine("[FAIL] Whisper model loading: cannot open or load USB:/TINY.BIN\n"
                 "@MK3 FATAL model_or_state\n");
        return ShutdownHalt;
    }
    if (whisper_model_n_mels(model) != 80 || !whisper_is_multilingual(model))
    {
        BootLine("[FAIL] Whisper model loading: expected multilingual Tiny (80 mel bands)\n"
                 "@MK3 FATAL model_or_state\n");
        return ShutdownHalt;
    }
    auto *state = whisper_init_state(model);
    if (!state)
    {
        BootLine("[FAIL] Whisper model loading: whisper_init_state returned null\n"
                 "@MK3 FATAL model_or_state\n");
        return ShutdownHalt;
    }""")
replace("benchmark.inc", "    mk2_reset_benchmark_state(state, LiveMic::Limit);",
        '    mk2_reset_benchmark_state(state, LiveMic::Limit);\n    BootLine("[OK] Whisper model loading\\n");')
replace("benchmark.inc", "    const bool micStarted = mic.Start();", r"""    BootLine("[START] I2S microphone initialization (INMP441 right channel)\n");
    // Defer RP1 DMA channel allocation and GPIO configuration until boot
    // checkpoints are visible.
    LiveMic mic(&mInterrupt);
    const bool micStarted = mic.Start();
    BootLine(micStarted && mic.IsActive()
        ? "[OK] I2S microphone initialization\n"
        : "[FAIL] I2S microphone initialization: Start failed or DMA inactive; USB audio available\n");
    BootLine("[START] READY\n");
    BootLine(micStarted && mic.IsActive()
        ? "[OK] READY\n"
        : "[OK] READY (USB audio only)\n");""")
replace("build.sh", "kernel_2712_mk3.img", "kernel_2712_mk3_debug.img")
