//
// kernel.cpp
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.
//
#include "kernel.h"

#include <ggml.h>
#include <whisper.h>

#include <cstdint>
#include <fstream>
#include <iostream>
#include <memory>
#include <vector>

static_assert(STDLIB_SUPPORT == 4 && AARCH == 64 && RASPPI == 5 && CORES == 4);
static_assert(__atomic_always_lock_free(sizeof(unsigned), nullptr));

namespace
{
constexpr const char *OutputPath = "USB:/D4CORE.TXT";
constexpr const char *AuditPath = "USB:/D4OPS.TXT";
constexpr const char *StablePath = "USB:/result.txt";

uint64_t Counter()
{
    uint64_t value;
    asm volatile("isb; mrs %0, cntvct_el0" : "=r"(value) :: "memory");
    return value;
}

uint64_t CounterFrequency()
{
    uint64_t value;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return value;
}

struct Operation
{
    ggml_op op;
    int unary;
    int sources[GGML_MAX_SRC];
    ggml_type destination;
    bool fused;
    unsigned count;
};

bool SameOperation(const Operation &left, const Operation &right)
{
    if (left.op != right.op || left.unary != right.unary
        || left.destination != right.destination || left.fused != right.fused)
        return false;
    for (unsigned i = 0; i < GGML_MAX_SRC; ++i)
        if (left.sources[i] != right.sources[i])
            return false;
    return true;
}

Operation operations[512]{};
unsigned operationCount{};
unsigned graphCount{};
bool auditOverflow{};

void WriteAudit(std::ostream &stream)
{
    stream << "Graphs: " << graphCount << "\n"
           << "Operation audit overflow: " << auditOverflow << "\n";
    for (unsigned i = 0; i < operationCount; ++i)
    {
        const auto &entry = operations[i];
        stream << ggml_op_name(entry.op);
        if (entry.unary >= 0)
            stream << '/' << ggml_unary_op_name(static_cast<ggml_unary_op>(entry.unary));
        stream << " inputs=";
        for (unsigned src = 0; src < GGML_MAX_SRC; ++src)
        {
            if (entry.sources[src] >= 0)
                stream << src << ':' << ggml_type_name(static_cast<ggml_type>(entry.sources[src])) << ' ';
        }
        stream << "output=" << ggml_type_name(entry.destination)
               << " fused=" << entry.fused << " count=" << entry.count << '\n';
    }
}

bool CompareStableText()
{
    std::ifstream stable("USB:/D1CORE.TXT", std::ios::binary);
    if (!stable)
        stable.open(StablePath, std::ios::binary);
    if (!stable)
    {
        std::cout << "[COMPARE] D1CORE.TXT and stable result.txt unavailable" << std::endl;
        return false;
    }

    std::ifstream current(OutputPath, std::ios::binary);
    if (!current)
    {
        std::cout << "[FAIL] Cannot read back D4CORE.TXT" << std::endl;
        return false;
    }

    using Traits = std::char_traits<char>;
    size_t offset = 0;
    for (;; ++offset)
    {
        const auto expected = stable.get();
        const auto actual = current.get();
        if (stable.bad() || current.bad())
        {
            std::cout << "[FAIL] USB comparison read error" << std::endl;
            return false;
        }
        if (expected != actual)
        {
            std::cout << "[COMPARE] Text differs at byte " << offset << std::endl;
            return false;
        }
        if (expected == Traits::eof())
        {
            std::cout << "[COMPARE] Text identical (" << offset << " bytes)" << std::endl;
            if (offset != 67)
                std::cout << "[COMPARE] Expected 67 bytes for the validated PCM" << std::endl;
            return offset == 67;
        }
    }
}
} // namespace

extern "C" bool mk2_baseline_core0()
{
    return HardwareCore() == 0;
}

extern "C" void mk2_baseline_graph()
{
    ++graphCount;
}

extern "C" void mk2_baseline_node(const ggml_tensor *node, bool fused)
{
    Operation entry{};
    entry.op = node->op;
    entry.unary = node->op == GGML_OP_UNARY ? ggml_get_unary_op(node) : -1;
    entry.destination = node->type;
    entry.fused = fused;
    entry.count = 1;
    for (unsigned i = 0; i < GGML_MAX_SRC; ++i)
        entry.sources[i] = node->src[i] ? static_cast<int>(node->src[i]->type) : -1;
    for (unsigned i = 0; i < operationCount; ++i)
    {
        if (SameOperation(operations[i], entry))
        {
            ++operations[i].count;
            return;
        }
    }
    if (operationCount < sizeof operations / sizeof operations[0])
        operations[operationCount++] = entry;
    else
        auditOverflow = true;
}

CKernel::CKernel(void) : CStdlibAppStdio("mk2-08d", "USB:")
{
    mActLED.Blink(5); // show we are alive
}

bool CKernel::Initialize(void)
{
    if (!CStdlibAppScreen::Initialize())
    {
        return false;
    }

    mLogger.Write(GetKernelName(), LogNotice, "Initializing USB...");

    if (!mUSBHCI.Initialize())
    {
        mLogger.Write(GetKernelName(), LogError,
                      "USB initialization FAILED");
        return false;
    }

    mLogger.Write(GetKernelName(), LogNotice,
                  "Mounting USB filesystem...");

    if (f_mount(&mFileSystem, "USB:", 1) != FR_OK)
    {
        mLogger.Write(GetKernelName(), LogError,
                      "USB filesystem mount FAILED");
        return false;
    }

    if (!mConsole.Initialize())
    {
        return false;
    }

    CGlueStdioInit(mConsole);

    if (!workers.Initialize() || !workers.Verify())
    {
        mLogger.Write(GetKernelName(), LogError, "Physical worker initialization failed");
        return false;
    }
    mLogger.Write(GetKernelName(), LogNotice,
                  "USB INITIALIZATION PASSED");

    return true;
}

CStdlibApp::TShutdownMode CKernel::Run(void)
{
    std::cout << std::endl;
    std::cout << "=== MK2-08D-4 WHISPER 4-CORE ==="
              << std::endl;

    std::cout << "GGML max cores: 4 (HW=0/1/2/3)" << std::endl;

    // 1. Audio file
    const char *audio_path = "USB:/AUDIO.PCM";

    std::cout << "[1] Opening Korean audio..."
              << std::endl;

    std::ifstream file(
        audio_path,
        std::ios::binary | std::ios::ate
    );

    if (!file.is_open()) {
        std::cout << "[FAIL] Audio file not found"
                  << std::endl;
        return ShutdownHalt;
    }

    std::streamoff size = file.tellg();

    if (size <= 0 ||
        size % sizeof(int16_t) != 0 ||
        size < 16000 * 2 ||
        size > 16000 * 2 * 10) {
        std::cout << "[FAIL] Invalid audio size"
                  << std::endl;
        return ShutdownHalt;
    }

    size_t samples_count =
        static_cast<size_t>(size) / sizeof(int16_t);

    std::vector<int16_t> pcm(samples_count);

    file.seekg(0, std::ios::beg);

    file.read(
        reinterpret_cast<char *>(pcm.data()),
        static_cast<std::streamsize>(size)
    );

    if (!file || file.gcount() != size) {
        std::cout << "[FAIL] Audio read error"
                  << std::endl;
        return ShutdownHalt;
    }

    file.close();

    std::vector<float> audio(samples_count);

    for (size_t i = 0; i < samples_count; ++i) {
        audio[i] =
            static_cast<float>(pcm[i]) / 32768.0f;
    }

    std::cout << "[PASS] Audio loaded" << std::endl;
    std::cout << "Samples: " << samples_count
              << std::endl;

    // 2. Initialize Whisper with inference state
    std::cout << "[2] Loading Whisper Tiny..."
              << std::endl;

    whisper_context_params ctx_params =
        whisper_context_default_params();

    ctx_params.use_gpu = false;

    const uint64_t modelStart = Counter();
    std::unique_ptr<whisper_context, decltype(&whisper_free)> ctx(
        whisper_init_from_file_with_params("USB:/TINY.BIN", ctx_params), whisper_free);

    const uint64_t modelEnd = Counter();
    if (!ctx) {
        std::cout << "[FAIL] Whisper initialization"
                  << std::endl;
        return ShutdownHalt;
    }

    const uint64_t frequency = CounterFrequency();
    std::cout << "[TIME] Model and state loading: "
              << (modelEnd - modelStart) * 1000ULL / frequency << " ms" << std::endl;
    std::cout << "[PASS] Whisper initialized"
              << std::endl;

    // 3. Configure inference
    whisper_full_params params =
        whisper_full_default_params(
            WHISPER_SAMPLING_GREEDY
        );

    params.language = "ko";
    params.translate = false;
    params.n_threads = 1;
    params.no_timestamps = true;
    params.print_progress = false;
    params.print_realtime = false;
    params.print_timestamps = false;
    params.print_special = false;

    std::cout << "[3] Running Korean STT..."
              << std::endl;


    // Exclude initialization from the inference operation inventory.
    operationCount = 0;
    graphCount = 0;
    auditOverflow = false;
    whisper_reset_timings(ctx.get());

    // ARM64 generic hardware timer
    const uint64_t timer_freq = frequency;
    const uint64_t timer_start = Counter();
    const int result = whisper_full(ctx.get(), params, audio.data(),
                                    static_cast<int>(audio.size()));
    const uint64_t timer_end = Counter();
    const bool stopped = workers.Stop();
    workers.WriteStats(std::cout);

    if (timer_freq > 0 && timer_end >= timer_start) {
        const uint64_t elapsed_us =
            ((timer_end - timer_start) * 1000000ULL) / timer_freq;

        std::cout << "[TIME] Inference: "
                  << elapsed_us / 1000 << " ms" << std::endl;

        std::cout << "[TIME] RTF x1000: "
                  << (elapsed_us * 16ULL) / audio.size()
                  << std::endl;
    }

    // MK2 profiling: internal Whisper stage timings
    std::cout << "[MK2] Whisper internal timings:"
              << std::endl;
    whisper_print_timings(ctx.get());
    std::cout << "CPU graphs: " << graphCount << std::endl;
    std::ofstream audit(AuditPath, std::ios::binary | std::ios::trunc);
    if (audit)
    {
        audit << "Whisper status: " << result << '\n';
        WriteAudit(audit);
        workers.WriteStats(audit);
        audit.close();
    }
    if (!audit || auditOverflow)
        std::cout << "[WARN] Operation audit incomplete" << std::endl;

    if (result != 0) {
        std::cout << "[FAIL] Whisper inference: "
                  << result << std::endl;
        return ShutdownHalt;
    }

    if (!stopped || !workers.AllWorked() || graphCount == 0) {
        std::cout << "[FAIL] Core participation or worker shutdown" << std::endl;
        return ShutdownHalt;
    }

    std::cout << "[PASS] Whisper inference"
              << std::endl;

    // 4. Print transcription
    std::cout << "=== TRANSCRIPTION ==="
              << std::endl;

    std::ofstream result_file(
        OutputPath,
        std::ios::binary | std::ios::trunc
    );

    int segments = whisper_full_n_segments(ctx.get());

    std::cout << "Segments: " << segments << std::endl;

    for (int i = 0; i < segments; ++i) {
        const char *text =
            whisper_full_get_segment_text(ctx.get(), i);

        if (text) {
            std::cout << "Segment " << i
                      << " processed." << std::endl;

            if (result_file.is_open()) {
                result_file << text << "\n";
            }
        }
    }

    if (!result_file.is_open()) {
        std::cout << "[FAIL] Cannot create D4CORE.TXT" << std::endl;
        return ShutdownHalt;
    }
    result_file.close();
    if (!result_file) {
        std::cout << "[FAIL] D4CORE.TXT write or close failed" << std::endl;
        return ShutdownHalt;
    }

    const bool sameText = CompareStableText();
    const bool completeAudit = audit && !auditOverflow;
    std::cout << (sameText && completeAudit ? "=== MK2-08D-4 STT FINISHED ==="
                                           : "=== MK2-08D-4 VERIFICATION INCOMPLETE ===") << std::endl;
    return ShutdownHalt;
}
