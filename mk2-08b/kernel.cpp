#include <arm_neon.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/multicore.h>
#include <circle/screen.h>
#include <circle/serial.h>
#include <circle/timer.h>
#include <circle/string.h>

#include <cstdarg>
#include <cstdint>

static_assert(STDLIB_SUPPORT == 4 && AARCH == 64 && RASPPI == 5 && CORES == 4);
static_assert(__atomic_always_lock_free(sizeof(uint32_t), nullptr));

namespace {

constexpr uint32_t Iterations = 100;
constexpr uint32_t TimeoutSeconds = 2;

struct alignas(64) Slot
{
    uint32_t command;
    uint32_t active;
    uint32_t ready;
    uint32_t halted;
    uint32_t arrived;
    uint32_t done;
    uint32_t hw;
    uint32_t executions;
    uint32_t partial;
    uint32_t checksum;
    uint32_t fp16Ok;
    uint32_t missing;
    uint32_t generationError;
};

static_assert(sizeof(Slot) == 64 && alignof(Slot) == 64);
Slot slots[CORES]{};
uint32_t stopRequested{};
uint64_t timeoutTicks{};

uint32_t Load(const uint32_t &value)
{
    return __atomic_load_n(&value, __ATOMIC_ACQUIRE);
}

void Publish(uint32_t &value, uint32_t next)
{
    __atomic_store_n(&value, next, __ATOMIC_RELEASE);
}

uint64_t Counter()
{
    uint64_t value;
    asm volatile("isb; mrs %0, cntvct_el0" : "=r"(value) :: "memory");
    return value;
}

uint64_t Frequency()
{
    uint64_t value;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return value;
}

unsigned HardwareCore()
{
    uint64_t value;
    asm volatile("mrs %0, mpidr_el1" : "=r"(value));
    return (value >> 8) & 0xff;
}

void Relax()
{
    asm volatile("yield" ::: "memory");
}

bool WaitFor(const uint32_t &word, uint32_t expected, uint64_t start)
{
    while (Load(word) != expected)
    {
        if (Counter() - start >= timeoutTicks)
            return false;
        Relax();
    }
    return true;
}

uint32_t Checksum(uint32_t value)
{
    for (uint32_t i = 0; i < 4096; ++i)
        value = (value ^ i) * 1664525u + 1013904223u;
    return value;
}

bool CheckFP16(uint32_t seed)
{
    const float16_t input[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const unsigned offset = (seed & 7u) + 1;
    const float16x8_t value = vfmaq_f16(vdupq_n_f16(static_cast<float16_t>(offset)),
                                        vld1q_f16(input), vdupq_n_f16(2));
    float16_t output[8];
    vst1q_f16(output, value);
    for (unsigned lane = 0; lane < 8; ++lane)
        if (static_cast<float>(output[lane]) != static_cast<float>(offset + 2 * (lane + 1)))
            return false;
    return true;
}

void Execute(unsigned core, uint32_t generation, uint32_t previous)
{
    Slot &slot = slots[core];
    slot.hw = HardwareCore();
    slot.generationError = generation != previous + 1;
    slot.missing = 0;
    if (core < slot.active)
    {
        ++slot.executions;
        const uint32_t seed = generation * 17 + slot.hw;
        slot.partial = Checksum(seed);
        slot.fp16Ok = CheckFP16(seed);

        // All active cores publish their arrival after phase one.
        // A worker cannot start phase two until it observes every arrival.
        Publish(slot.arrived, generation);
        const uint64_t start = Counter();
        for (unsigned peer = 0; peer < slot.active; ++peer)
        {
            while (Load(slots[peer].arrived) != generation)
            {
                if (Load(stopRequested) || Counter() - start >= timeoutTicks)
                {
                    slot.missing |= 1u << peer;
                    break;
                }
                Relax();
            }
        }
        if (!slot.missing)
        {
            uint32_t combined = slot.partial ^ 0x87654321u;
            for (unsigned peer = 0; peer < slot.active; ++peer)
                combined += slots[peer].partial;
            slot.checksum = Checksum(combined);
        }
    }
    Publish(slot.done, generation);
}

class Workers : public CMultiCoreSupport
{
public:
    Workers() : CMultiCoreSupport(CMemorySystem::Get()) {}

    void Run(unsigned core) override
    {
        Slot &slot = slots[core];
        slot.hw = HardwareCore();
        Publish(slot.ready, 1);

        uint32_t previous = 0;
        while (!Load(stopRequested))
        {
            const uint32_t generation = Load(slot.command);
            if (generation == previous)
            {
                Relax();
                continue;
            }
            Execute(core, generation, previous);
            previous = generation;
        }
        Publish(slot.halted, 1);
    }
};

class Kernel
{
public:
    Kernel()
        : screen(options.GetWidth(), options.GetHeight()), timer(&interrupt),
          logger(LogError, &timer)
    {
    }

    void Run()
    {
        serialEnabled = serial.Initialize(115200);
        screenEnabled = screen.Initialize();
        if (!logger.Initialize(serialEnabled ? static_cast<CDevice *>(&serial) : &screen)
            || !interrupt.Initialize() || !timer.Initialize())
        {
            Print("FAIL: Circle device initialization\nMK2-08B TEST FAILED\n");
            return;
        }

        Print("=== MK2-08B MULTICORE TEST ===\n\n");
        timeoutTicks = Frequency() * TimeoutSeconds;
        slots[0].hw = HardwareCore();
        Publish(slots[0].ready, 1);
        bool pass = timeoutTicks != 0;
        if (!pass)
            Print("FAIL: CNTFRQ_EL0 is zero\n");
        else if (!workers.Initialize())
        {
            Print("FAIL: Circle secondary startup (see serial log)\n");
            pass = false;
        }

        if (pass)
            pass = CheckReady();

        const unsigned modes[] = {1, 2, 4, 2, 1};
        for (unsigned active : modes)
        {
            if (!pass)
                break;
            Print("\nMode: %u CORE%s\nIterations: %u\n", active, active == 1 ? "" : "S", Iterations);
            for (unsigned i = 0; i < Iterations && pass; ++i)
                pass = RunJob(active);
            Print("Result: %s\n", pass ? "PASS" : "FAIL");
        }

        Publish(stopRequested, 1);
        const uint64_t start = Counter();
        for (unsigned core = 1; core < CORES; ++core)
        {
            if (!WaitFor(slots[core].halted, 1, start))
            {
                ++timeouts;
                Print("FAIL: Core %u shutdown timeout\n", core);
                pass = false;
            }
        }
        Print("\nGeneration mismatch: %u\nChecksum mismatch: %u\nTimeouts: %u\n",
              generationMismatches, checksumMismatches, timeouts);
        Print("FP16 mismatch: %u\nParticipation mismatch: %u\n",
              fp16Mismatches, participationMismatches);
        Print("%s\n", pass ? "MK2-08B ALL TESTS PASS" : "MK2-08B TEST FAILED");
    }

private:
    bool CheckReady()
    {
        const uint64_t start = Counter();
        bool pass = true;
        for (unsigned core = 0; core < CORES; ++core)
        {
            if (!WaitFor(slots[core].ready, 1, start))
            {
                ++timeouts;
                Print("FAIL: Core %u readiness timeout\n", core);
                pass = false;
            }
            else if (slots[core].hw != core)
            {
                Print("FAIL: Core %u reported HW=%u\n", core, slots[core].hw);
                pass = false;
            }
            else
                Print("Core %u ready HW=%u\n", core, slots[core].hw);
        }
        return pass;
    }

    bool RunJob(unsigned active)
    {
        ++generation;
        for (unsigned core = 0; core < CORES; ++core)
        {
            slots[core].active = active;
            Publish(slots[core].command, generation);
        }
        Execute(0, generation, generation - 1);

        const uint64_t start = Counter();
        bool pass = true;
        uint32_t partials[CORES]{};
        uint32_t total = 0;
        for (unsigned core = 0; core < active; ++core)
        {
            partials[core] = Checksum(generation * 17 + core);
            total += partials[core];
        }
        for (unsigned core = 0; core < CORES; ++core)
        {
            Slot &slot = slots[core];
            if (!WaitFor(slot.done, generation, start))
            {
                ++timeouts;
                Print("FAIL: Core %u completion timeout gen=%u done=%u\n",
                      core, generation, Load(slot.done));
                pass = false;
                continue;
            }
            if (slot.generationError || Load(slot.command) != generation)
            {
                ++generationMismatches;
                Print("FAIL: Core %u command/completion sequence gen=%u\n", core, generation);
                pass = false;
            }
            const bool participating = core < active;
            if (participating)
                ++expectedExecutions[core];
            if (slot.executions != expectedExecutions[core]
                || (Load(slot.arrived) == generation) != participating
                || slot.hw != core)
            {
                ++participationMismatches;
                Print("FAIL: Core %u participation gen=%u count=%u expected=%u HW=%u\n",
                      core, generation, slot.executions, expectedExecutions[core], slot.hw);
                pass = false;
            }
            if (slot.missing)
            {
                ++timeouts;
                Print("FAIL: Core %u barrier timeout gen=%u missing-mask=0x%x\n",
                      core, generation, slot.missing);
                pass = false;
            }
            if (participating && !slot.missing)
            {
                const uint32_t expected = Checksum((partials[core] ^ 0x87654321u) + total);
                if (slot.checksum != expected)
                {
                    ++checksumMismatches;
                    Print("FAIL: Core %u checksum gen=%u got=%08x expected=%08x\n",
                          core, generation, slot.checksum, expected);
                    pass = false;
                }
                if (!slot.fp16Ok)
                {
                    ++fp16Mismatches;
                    Print("FAIL: Core %u FP16 gen=%u\n", core, generation);
                    pass = false;
                }
            }
        }
        return pass;
    }

    void Print(const char *format, ...)
    {
        CString message;
        va_list args;
        va_start(args, format);
        message.FormatV(format, args);
        va_end(args);
        const auto count = message.GetLength();
        if (screenEnabled)
            screen.Write(static_cast<const char *>(message), count);
        if (serialEnabled)
            serial.Write(static_cast<const char *>(message), count);
    }

    CKernelOptions options;
    CDeviceNameService devices;
    CScreenDevice screen;
    CSerialDevice serial;
    CExceptionHandler exceptions;
    CInterruptSystem interrupt;
    CTimer timer;
    CLogger logger;
    Workers workers;
    bool screenEnabled{};
    bool serialEnabled{};
    uint32_t generation{};
    uint32_t expectedExecutions[CORES]{};
    unsigned generationMismatches{};
    unsigned checksumMismatches{};
    unsigned fp16Mismatches{};
    unsigned participationMismatches{};
    unsigned timeouts{};
};

} // namespace

int main()
{
    Kernel kernel;
    kernel.Run();
    // Keep the final report visible even when a secondary core failed to boot.
    for (;;)
        asm volatile("wfi" ::: "memory");
}
