#pragma once

#include <circle/sound/i2ssoundbasedevice.h>
#include <circle/spinlock.h>

class LiveMic final : public CI2SSoundBaseDevice
{
public:
    static constexpr unsigned Rate = 16000;
    static constexpr unsigned Limit = 15 * Rate;

    explicit LiveMic(CInterruptSystem *interrupt)
        : CI2SSoundBaseDevice(interrupt, Rate, 256, FALSE, nullptr, 0, DeviceModeRXOnly)
    {
    }

    void Begin(float *audio)
    {
        lock.Acquire();
        destination = audio;
        count = 0;
        peak = 0;
        lock.Release();
    }

    unsigned Size()
    {
        lock.Acquire();
        const unsigned size = count;
        lock.Release();
        return size;
    }

    unsigned Finish(unsigned &peakOut)
    {
        lock.Acquire();
        destination = nullptr;
        const unsigned size = count;
        peakOut = peak;
        lock.Release();
        return size;
    }

protected:
    void PutChunk(const u32 *words, unsigned wordCount) override
    {
        lock.Acquire();
        // Circle supplies interleaved left/right words. L/R high drives the right slot.
        for (unsigned i = 1; destination && count < Limit && i < wordCount; i += 2)
        {
            const auto raw = words[i] & 0xFFFFFF;
            const int sample = static_cast<int>(raw ^ 0x800000) - 0x800000;
            const unsigned magnitude = sample < 0 ? -sample : sample;
            if (magnitude > peak)
                peak = magnitude;
            const float amplified = sample * (8.0f / 8388608.0f);
            destination[count++] = amplified > 1 ? 1 : amplified < -1 ? -1 : amplified;
        }
        lock.Release();
    }

private:
    CSpinLock lock;
    float *destination = nullptr;
    unsigned count = 0;
    unsigned peak = 0;
};
