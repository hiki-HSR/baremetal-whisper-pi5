// Included by the staged MK2 v2 kernel, with its timer and 4-core dispatch.
#include <cstdio>
#include <cstring>

extern "C" void mk2_reset_benchmark_state(whisper_state *, int);
extern "C" void mk2_measure_state_timings(whisper_state *, int64_t *, int64_t *);

namespace
{
float liveAudio[LiveMic::Limit];

void Send(CSerialDevice &serial, const char *data, size_t size)
{
    while (size)
    {
        const int written = serial.Write(data, size);
        if (written <= 0)
        {
            CTimer::SimpleusDelay(100);
            continue;
        }
        data += written;
        size -= written;
    }
}

void Send(CSerialDevice &serial, const char *line)
{
    Send(serial, line, std::strlen(line));
}

unsigned LE16(const unsigned char *data)
{
    return data[0] | (unsigned(data[1]) << 8);
}

uint32_t LE32(const unsigned char *data)
{
    return LE16(data) | (uint32_t(LE16(data + 2)) << 16);
}

unsigned ReadSamples(FILE *file, unsigned bytes)
{
    if (bytes == 0 || bytes % 2 || bytes / 2 > LiveMic::Limit)
        return 0;
    unsigned char block[512];
    unsigned samples = 0;
    while (bytes)
    {
        const unsigned length = bytes < sizeof block ? bytes : sizeof block;
        if (std::fread(block, 1, length, file) != length)
            return 0;
        for (unsigned i = 0; i < length; i += 2)
        {
            const int sample = static_cast<int>(LE16(block + i) ^ 0x8000) - 0x8000;
            liveAudio[samples++] = sample / 32768.0f;
        }
        bytes -= length;
    }
    return samples;
}

unsigned ReadWav(FILE *file)
{
    unsigned char header[12];
    if (std::fread(header, 1, sizeof header, file) != sizeof header ||
        std::memcmp(header, "RIFF", 4) || std::memcmp(header + 8, "WAVE", 4))
        return 0;
    uint32_t remaining = LE32(header + 4);
    if (remaining < 4)
        return 0;
    remaining -= 4;
    bool pcmFormat = false;
    while (remaining >= 8)
    {
        unsigned char chunk[8];
        if (std::fread(chunk, 1, sizeof chunk, file) != sizeof chunk)
            return 0;
        remaining -= 8;
        const uint32_t size = LE32(chunk + 4);
        if (size > remaining || (size & 1) > remaining - size)
            return 0;
        if (!std::memcmp(chunk, "data", 4))
            return pcmFormat ? ReadSamples(file, size) : 0;
        if (!std::memcmp(chunk, "fmt ", 4))
        {
            unsigned char format[16];
            if (size < sizeof format || std::fread(format, 1, sizeof format, file) != sizeof format)
                return 0;
            pcmFormat = LE16(format) == 1 && LE16(format + 2) == 1 &&
                        LE32(format + 4) == LiveMic::Rate && LE16(format + 12) == 2 &&
                        LE16(format + 14) == 16;
            if (std::fseek(file, size - sizeof format + (size & 1), SEEK_CUR))
                return 0;
        }
        else if (std::fseek(file, size + (size & 1), SEEK_CUR))
            return 0;
        remaining -= size + (size & 1);
    }
    return 0;
}

unsigned ReadFile(bool wav)
{
    FILE *file = std::fopen(wav ? "USB:/AUDIO.WAV" : "USB:/AUDIO.PCM", "rb");
    if (!file)
        return 0;
    unsigned samples = 0;
    if (wav)
        samples = ReadWav(file);
    else if (!std::fseek(file, 0, SEEK_END))
    {
        const long size = std::ftell(file);
        if (size > 0 && size <= 2 * LiveMic::Limit && !std::fseek(file, 0, SEEK_SET))
            samples = ReadSamples(file, static_cast<unsigned>(size));
    }
    std::fclose(file);
    return samples;
}
} // namespace

CStdlibApp::TShutdownMode CKernel::Run()
{
    Send(mSerial, "@MK3 LOADING\n");
    const auto frequency = CounterFrequency();
    if (!frequency)
    {
        Send(mSerial, "@MK3 FATAL timer\n");
        return ShutdownHalt;
    }
    const auto elapsedUs = [frequency](uint64_t ticks) { return ticks * 1000000ULL / frequency; };
    selectedCores = 4;
    auto modelParams = whisper_context_default_params();
    modelParams.use_gpu = false;
    const auto loadStart = Counter();
    auto *model = whisper_init_from_file_with_params_no_state("USB:/TINY.BIN", modelParams);
    auto *state = model ? whisper_init_state(model) : nullptr;
    if (!state || whisper_model_n_mels(model) != 80 || !whisper_is_multilingual(model))
    {
        Send(mSerial, "@MK3 FATAL model_or_state\n");
        return ShutdownHalt;
    }
    const auto loadUs = elapsedUs(Counter() - loadStart);
    auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    params.language = "ko";
    params.n_threads = 1; // ggml uses selectedCores. Whisper mel stays on core 0.
    params.vad = false;
    params.no_timestamps = true;
    params.print_progress = false;
    params.print_realtime = false;
    params.print_timestamps = false;
    params.print_special = false;
    params.no_context = true;
    params.temperature_inc = 0.0f; // Keep the decoder count fixed across requests.
    mk2_reset_benchmark_state(state, LiveMic::Limit);

    char response[256];
    bool recording = false;
    uint64_t recordStart = 0;
    const bool micStarted = mic.Start();
    auto ready = [&] {
        std::snprintf(response, sizeof response, "@MK3 READY mic=%u load_us=%llu\n",
                      unsigned(micStarted && mic.IsActive()), static_cast<unsigned long long>(loadUs));
        Send(mSerial, response);
    };

    auto infer = [&](unsigned samples) {
        if (!workers.Idle())
        {
            Send(mSerial, "@MK3 FATAL worker_sync\n");
            for (;;) asm volatile("wfe" ::: "memory");
        }
        mk2_reset_benchmark_state(state, samples);
        graphCount = 0;
        const auto start = Counter();
        const int status = whisper_full_with_state(model, state, params, liveAudio, samples);
        const auto inferenceUs = elapsedUs(Counter() - start);
        if (!workers.Idle())
        {
            Send(mSerial, "@MK3 FATAL worker_sync\n");
            for (;;) asm volatile("wfe" ::: "memory");
        }
        if (status || !graphCount)
        {
            std::snprintf(response, sizeof response, "@MK3 ERROR whisper=%d graphs=%u\n", status, graphCount);
            Send(mSerial, response);
            return;
        }

        for (int i = 0; i < whisper_full_n_segments_from_state(state); ++i)
        {
            const char *segment = whisper_full_get_segment_text_from_state(state, i);
            if (!segment)
                continue;
            Send(mSerial, "@MK3 TEXT ");
            while (*segment)
            {
                const char c = *segment++;
                const char safe = c == '\n' || c == '\r' ? ' ' : c;
                Send(mSerial, &safe, 1);
            }
            Send(mSerial, "\n");
        }
        int64_t encoderUs = 0, decoderUs = 0;
        mk2_measure_state_timings(state, &encoderUs, &decoderUs);
        std::snprintf(response, sizeof response,
                      "@MK3 PERF samples=%u cores=4 inference_us=%llu encoder_us=%lld decoder_us=%lld rtf_x1000=%llu heap_low=%llu\n",
                      samples, static_cast<unsigned long long>(inferenceUs),
                      static_cast<long long>(encoderUs), static_cast<long long>(decoderUs),
                      static_cast<unsigned long long>(inferenceUs * LiveMic::Rate / (1000ULL * samples)),
                      static_cast<unsigned long long>(CMemorySystem::Get()->GetHeapFreeSpace(HEAP_LOW)));
        Send(mSerial, response);
    };

    auto discardBusyInput = [&] {
        char pending;
        for (unsigned i = 0; i < 2048 && mSerial.Read(&pending, 1) != 0; ++i)
        {
        }
    };

    auto finish = [&](const char *reason) {
        unsigned peak = 0;
        const unsigned samples = mic.Finish(peak);
        recording = false;
        std::snprintf(response, sizeof response, "@MK3 CAPTURE samples=%u peak24=%u reason=%s\n", samples, peak, reason);
        Send(mSerial, response);
        if (samples < LiveMic::Rate / 4 || !peak)
            Send(mSerial, "@MK3 ERROR no_mic_signal_or_short_recording\n");
        else
        {
            Send(mSerial, "@MK3 BUSY\n");
            infer(samples);
            discardBusyInput();
        }
        ready();
    };

    // One-byte commands are atomic and need no line parser. S=start, E=end,
    // ?=status, W=WAV, P=raw PCM. UART RX stays active during inference.
    ready();
    for (;;)
    {
        if (recording && !mic.IsActive())
        {
            unsigned peak = 0;
            mic.Finish(peak);
            recording = false;
            Send(mSerial, "@MK3 ERROR microphone_dma\n");
            ready();
        }
        if (recording && (mic.Size() >= LiveMic::Limit || Counter() - recordStart >= 15 * frequency))
            finish("limit");

        char command;
        if (mSerial.Read(&command, 1) != 1)
        {
            mTimer.MsDelay(1);
            continue;
        }

        switch (command)
        {
        case '?':
            if (recording)
                Send(mSerial, "@MK3 RECORDING\n");
            else
                ready();
            break;
        case 'S':
            if (recording)
                Send(mSerial, "@MK3 RECORDING\n");
            else if (!micStarted || !mic.IsActive())
            {
                Send(mSerial, "@MK3 ERROR microphone_unavailable\n");
                ready();
            }
            else
            {
                recordStart = Counter();
                mic.Begin(liveAudio);
                recording = true;
                Send(mSerial, "@MK3 RECORDING\n");
            }
            break;
        case 'E':
            if (recording)
                finish("stop");
            else
                ready();
            break;
        case 'W':
        case 'P':
            if (recording)
            {
                Send(mSerial, "@MK3 RECORDING\n");
                break;
            }
            Send(mSerial, "@MK3 BUSY\n");
            if (const auto samples = ReadFile(command == 'W'))
                infer(samples);
            else
                Send(mSerial, "@MK3 ERROR audio_file_missing_or_invalid\n");
            discardBusyInput();
            ready();
            break;
        }
    }
}
