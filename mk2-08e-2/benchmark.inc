#include "journal.h"

extern "C" void mk2_reset_benchmark_state(whisper_state *, int);
extern "C" void mk2_benchmark_buffer_sizes(whisper_state *, size_t *);

namespace
{
void PrintHeap(const char *phase)
{
    auto *memory = CMemorySystem::Get();
    std::cout << "[MEM] " << phase
              << " low_contiguous_tail=" << memory->GetHeapFreeSpace(HEAP_LOW)
              << " high_contiguous_tail=" << memory->GetHeapFreeSpace(HEAP_HIGH)
              << std::endl;
}

void PrintBuffers(whisper_state *state)
{
    size_t bytes[13]{};
    mk2_benchmark_buffer_sizes(state, bytes);
    std::cout << "[MEM] compute+meta conv/encode/cross/decode="
              << bytes[0] << '/' << bytes[1] << '/' << bytes[2] << '/' << bytes[3]
              << " scheduler_arena=" << bytes[4] << '/' << bytes[5] << '/' << bytes[6] << '/' << bytes[7]
              << " KV self/cross/pad=" << bytes[8] << '/' << bytes[9] << '/' << bytes[10]
              << " mel_padding=" << bytes[11] << " mel_data=" << bytes[12] << std::endl;
}

std::string ReadReference()
{
    std::ifstream file("USB:/D1CORE.TXT", std::ios::binary);
    if (!file)
        file.open(StablePath, std::ios::binary);
    if (!file)
        return {};
    char bytes[68];
    file.read(bytes, sizeof bytes);
    return file.eof() && !file.bad() && file.gcount() == 67
        ? std::string(bytes, 67) : std::string{};
}

std::vector<float> ReadAudio()
{
    std::ifstream file("USB:/AUDIO.PCM", std::ios::binary | std::ios::ate);
    const std::streamoff length = file.tellg();
    if (length < 32000 || length > 320000 || length % sizeof(int16_t) != 0)
        return {};
    std::vector<int16_t> pcm(static_cast<size_t>(length) / sizeof(int16_t));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(pcm.data()), length))
        return {};
    std::vector<float> audio(pcm.size());
    for (size_t i = 0; i < audio.size(); ++i)
        audio[i] = pcm[i] / 32768.0f;
    return audio;
}

bool Matches(whisper_state *state, const std::string &reference)
{
    std::string text;
    for (int i = 0; i < whisper_full_n_segments_from_state(state); ++i)
    {
        const char *segment = whisper_full_get_segment_text_from_state(state, i);
        if (!segment)
            return false;
        text += segment;
        text += '\n';
        if (text.size() > reference.size())
            return false;
    }
    return text == reference;
}
} // namespace

CStdlibApp::TShutdownMode CKernel::Run()
{
    std::cout << "=== MK2-08E-2 AUTOBENCH v2 ===\n";
    autobench::Journal journal{"USB:/ERUN.CSV"};
    if (!journal.Open())
    {
        std::cout << "[FAIL] ERUN.CSV unreadable, incompatible or incomplete; archive it before retrying" << std::endl;
        return ShutdownHalt;
    }

    const auto reference = ReadReference();
    const auto audio = ReadAudio();
    const auto frequency = CounterFrequency();
    if (reference.empty() || audio.empty() || !frequency)
    {
        std::cout << "[FAIL] Reference (67 bytes), PCM or hardware timer invalid" << std::endl;
        return ShutdownHalt;
    }
    const auto elapsedUs = [frequency](uint64_t ticks) { return ticks * 1000000ULL / frequency; };

    selectedCores = 1;
    auto contextParams = whisper_context_default_params();
    contextParams.use_gpu = false;
    const auto loadStart = Counter();
    std::unique_ptr<whisper_context, decltype(&whisper_free)> model(
        whisper_init_from_file_with_params_no_state("USB:/TINY.BIN", contextParams), whisper_free);
    const auto loadUs = elapsedUs(Counter() - loadStart);
    if (!model)
    {
        std::cout << "[FAIL] TINY.BIN model loading" << std::endl;
        return ShutdownHalt;
    }
    std::cout << "run_id=" << journal.runId << " model_load_us=" << loadUs << std::endl;

    auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    params.language = "ko";
    params.translate = false;
    params.n_threads = 1;
    params.vad = false;
    params.no_timestamps = true;
    params.print_progress = false;
    params.print_realtime = false;
    params.print_timestamps = false;
    params.print_special = false;

    PrintHeap("before_state_init");
    std::unique_ptr<whisper_state, decltype(&whisper_free_state)> state(
        whisper_init_state(model.get()), whisper_free_state);
    if (!state)
    {
        std::cout << "[FAIL] Whisper state initialization" << std::endl;
        return ShutdownHalt;
    }
    PrintHeap("after_state_init");
    PrintBuffers(state.get());

    for (unsigned sequence = 1; sequence <= autobench::Runs; ++sequence)
    {
        const unsigned cores = autobench::Order[sequence - 1];
        std::cout << "run_id=" << journal.runId << " sequence=" << sequence
                  << " cores=" << cores << std::endl;
        if (!workers.Idle())
        {
            mLogger.Write(GetKernelName(), LogPanic, "Outstanding graph before core switch");
            for (;;) asm volatile("wfe" ::: "memory");
        }
        PrintHeap("before_core_switch");
        selectedCores = cores;
        mk2_reset_benchmark_state(state.get(), static_cast<int>(audio.size()));
        PrintHeap("after_round_reset");
        graphCount = 0;
        const auto start = Counter();
        // With VAD disabled this is the core path of whisper_full().
        const int status = whisper_full_with_state(model.get(), state.get(), params,
                                                   audio.data(), static_cast<int>(audio.size()));
        const auto inferenceUs = elapsedUs(Counter() - start);
        if (!workers.Idle())
        {
            mLogger.Write(GetKernelName(), LogPanic, "Outstanding graph before state release");
            for (;;) asm volatile("wfe" ::: "memory");
        }
        if (status || !graphCount || !inferenceUs)
        {
            std::cout << "[FAIL] Whisper status=" << status << " graphs=" << graphCount << std::endl;
            return ShutdownHalt;
        }
        if (!Matches(state.get(), reference))
        {
            std::cout << "[FAIL] Transcription differs from 67-byte reference" << std::endl;
            return ShutdownHalt;
        }

        int64_t encoderUs = 0, decoderUs = 0;
        mk2_measure_state_timings(state.get(), &encoderUs, &decoderUs);
        if (encoderUs < 0 || decoderUs < 0 ||
            !journal.Record(sequence, loadUs, inferenceUs, encoderUs, decoderUs, audio.size()))
        {
            std::cout << "[FAIL] Timing or ERUN.CSV append/flush/close" << std::endl;
            return ShutdownHalt;
        }
        std::cout << "[OK] inference_us=" << inferenceUs << " encoder_us=" << encoderUs
                  << " decoder_us=" << decoderUs << " text_match=67 bytes" << std::endl;
        PrintHeap("after_round");
        PrintBuffers(state.get());
    }

    PrintHeap("before_state_free");
    state.reset();
    PrintHeap("after_state_free");

    if (!workers.Stop())
        std::cout << "[FAIL] Worker shutdown" << std::endl;
    else
        std::cout << "=== MK2-08E-2 AUTOBENCH FINISHED (9/9) ===" << std::endl;
    return ShutdownHalt;
}
