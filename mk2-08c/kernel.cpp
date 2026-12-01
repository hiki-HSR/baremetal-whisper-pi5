#include "bridge.h"
#include <ggml.h>
#include <ggml-cpu.h>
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
#include <cmath>
#include <cstring>
#include <initializer_list>

static_assert(STDLIB_SUPPORT == 4 && AARCH == 64 && RASPPI == 5 && CORES == 4);
static_assert(__atomic_always_lock_free(sizeof(uint32_t), nullptr));

namespace {

constexpr uint32_t Iterations = 20;
constexpr unsigned Width = 64;
constexpr unsigned Elements = Width * Width;
constexpr unsigned ExpectedBarriers = 4;
constexpr unsigned ExpectedChunks = 16;
constexpr unsigned ScratchSize = 32 * 1024;
constexpr unsigned GuardSize = 64;
constexpr unsigned GuardByte = 0xa5;
constexpr float Tolerance = 1e-5f;
constexpr uint32_t TimeoutSeconds = 2;

struct alignas(64) Slot
{
    uint32_t command;
    uint32_t active;
    uint32_t ready;
    uint32_t halted;
    uint32_t done;
    uint32_t hw;
    uint32_t executions;
    uint32_t chunks;
    uint32_t barriers;
    uint32_t inGraph;
    uint32_t generationError;
};

static_assert(sizeof(Slot) == 64 && alignof(Slot) == 64);
Slot slots[CORES]{};
uint32_t stopRequested{};
uint64_t timeoutTicks{};
uint64_t graphStart{};
uint32_t firstFault{};
uint32_t currentGeneration{};

alignas(64) unsigned char arenas[2][256 * 1024];
alignas(64) unsigned char scratch[GuardSize + ScratchSize + GuardSize];

[[noreturn]] void Park()
{
    for (;;)
        asm volatile("wfe" ::: "memory");
}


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

[[noreturn]] void ReportFault(uint32_t code);

[[noreturn]] void Fault(unsigned kind, unsigned detail, unsigned arrived = 0, unsigned expected = 0)
{
    const unsigned core = HardwareCore();
    const uint32_t code = (kind << 28) | ((core & 15) << 24) |
                          ((expected & 15) << 20) | ((arrived & 15) << 16) | (detail & 0xffff);
    uint32_t empty = 0;
    __atomic_compare_exchange_n(&firstFault, &empty, code, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    if (core == 0)
        ReportFault(Load(firstFault));
    Park();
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

void Execute(unsigned core, uint32_t generation, uint32_t previous)
{
    Slot &slot = slots[core];
    slot.hw = HardwareCore();
    slot.generationError = generation != previous + 1;
    slot.chunks = 0;
    slot.barriers = 0;
    if (core < slot.active)
    {
        ++slot.executions;
        Publish(slot.inGraph, 1);
        mk2_graph_run(core);
        Publish(slot.inGraph, 0);
    }
    Publish(slot.done, generation);
}

float Input(unsigned index, unsigned salt)
{
    return static_cast<int>((index * 13 + index / Width * 7 + salt) % 23 % 7) - 3;
}

struct TestGraph
{
    ggml_context *context{};
    ggml_cgraph *graph{};
    ggml_tensor *output{};
    float baseline[Elements]{};
    float reference[Elements]{};
    const char *name{};

    bool Initialize(unsigned format)
    {
        name = format == 0 ? "FP32" : "FP16 x FP32";
        context = ggml_init({sizeof arenas[format], arenas[format], false});
        if (!context)
            return false;
        auto *weights = ggml_new_tensor_2d(context, format == 0 ? GGML_TYPE_F32 : GGML_TYPE_F16, Width, Width);
        auto *input = ggml_new_tensor_2d(context, GGML_TYPE_F32, Width, Width);
        auto *bias = ggml_new_tensor_2d(context, GGML_TYPE_F32, Width, Width);
        for (unsigned i = 0; i < Elements; ++i)
        {
            const float weight = Input(i, 3);
            if (format == 0)
                static_cast<float *>(weights->data)[i] = weight;
            else
                static_cast<ggml_fp16_t *>(weights->data)[i] = ggml_fp32_to_fp16(weight);
            static_cast<float *>(input->data)[i] = Input(i, 11);
            static_cast<float *>(bias->data)[i] = 1.0f + Input(i, 17) / 8.0f;
        }

        auto *product = ggml_mul_mat(context, weights, input);
        output = ggml_mul(context, ggml_add(context, product, bias), bias);
        graph = ggml_new_graph_custom(context, 16, false);
        ggml_build_forward_expand(graph, output);
        for (unsigned col = 0; col < Width; ++col)
        {
            for (unsigned row = 0; row < Width; ++row)
            {
                const unsigned index = col * Width + row;
                float sum = 0;
                for (unsigned k = 0; k < Width; ++k)
                    sum += Input(row * Width + k, 3) * Input(col * Width + k, 11);
                const float addend = 1.0f + Input(index, 17) / 8.0f;
                reference[index] = (sum + addend) * addend;
            }
        }
        return ggml_graph_n_nodes(graph) == 3;
    }
};

TestGraph tests[2];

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
            Print("FAIL: Circle devices\nMK2-08C TEST FAILED\n");
            return;
        }

        Print("=== MK2-08C GGML MULTICORE TEST ===\n");
        frequency = Frequency();
        timeoutTicks = frequency * TimeoutSeconds;
        slots[0].hw = HardwareCore();
        Publish(slots[0].ready, 1);
        bool pass = frequency && workers.Initialize();
        if (!pass)
            Print("FAIL: counter or Circle secondary startup\n");
        if (pass)
            pass = CheckReady();
        if (pass)
        {
            ggml_cpu_init();
            pass = tests[0].Initialize(0) && tests[1].Initialize(1);
            if (!pass)
                Print("FAIL: graph initialization or node count\n");
        }
        if (pass)
            Print("GGML graph nodes: 3 (MUL_MAT, ADD, MUL)\n");

        for (unsigned active : {1u, 2u, 4u})
        {
            if (!pass)
                break;
            Print("\nCore count: %u\n", active);
            for (auto &test : tests)
            {
                auto plan = ggml_graph_plan(test.graph, active, nullptr);
                plan.use_ref = true;
                plan.work_data = scratch + GuardSize;
                if (plan.n_threads != static_cast<int>(active) || plan.work_size > ScratchSize
                    || (&test == &tests[1] && plan.work_size < Elements * sizeof(ggml_fp16_t)))
                {
                    Print("FAIL: %s invalid plan threads=%d scratch=%u\n",
                          test.name, plan.n_threads, static_cast<unsigned>(plan.work_size));
                    pass = false;
                    break;
                }
                uint64_t ticks = 0;
                uint32_t jobs[CORES]{};
                uint32_t chunks[CORES]{};
                for (unsigned iteration = 0; iteration < Iterations && pass; ++iteration)
                    pass = RunGraph(test, plan, active, iteration, ticks, jobs, chunks);
                const unsigned us = ticks * 1000000ull / frequency;
                Print("%s %u runs, scratch=%u B, Time: %u.%03u ms\n",
                      test.name, Iterations, static_cast<unsigned>(plan.work_size), us / 1000, us % 1000);
                Print("Jobs %u/%u/%u/%u; chunks %u/%u/%u/%u\n",
                      jobs[0], jobs[1], jobs[2], jobs[3], chunks[0], chunks[1], chunks[2], chunks[3]);
                if (!pass)
                    break;
            }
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
        Print("\nResult mismatch: %u\nTimeouts: %u\n", mismatches, timeouts);
        Print("Barrier mismatch: %u; scratch mismatch: %u\n", barrierMismatches, scratchMismatches);
        Print("%s\n", pass ? "MK2-08C ALL TESTS PASS" : "MK2-08C TEST FAILED");
    }

    [[noreturn]] void PrintFault(uint32_t code)
    {
        const unsigned kind = code >> 28;
        Print("FAIL: %s core=%u gen=%u detail=%u arrived=%u expected=%u\n",
              kind == 1 ? "barrier timeout" : kind == 2 ? "ggml assertion" :
              kind == 3 ? "worker identity" : "completion timeout",
              (code >> 24) & 15, currentGeneration, code & 0xffff,
              (code >> 16) & 15, (code >> 20) & 15);
        Print("Timeouts: %u\nMK2-08C TEST FAILED\n", timeouts + (kind == 1 || kind == 4));
        Park();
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

    bool RunGraph(TestGraph &test, ggml_cplan &plan, unsigned active, unsigned iteration,
                  uint64_t &ticks, uint32_t (&jobs)[CORES], uint32_t (&chunks)[CORES])
    {
        std::memset(scratch, GuardByte, sizeof scratch);
        for (int node = 0; node < ggml_graph_n_nodes(test.graph); ++node)
        {
            auto *data = static_cast<float *>(ggml_graph_node(test.graph, node)->data);
            for (unsigned i = 0; i < Elements; ++i)
                data[i] = 77777.0f;
        }

        ++currentGeneration;
        if (!mk2_graph_prepare(test.graph, &plan, active, currentGeneration))
        {
            Print("FAIL: graph prepare gen=%u\n", currentGeneration);
            return false;
        }

        graphStart = Counter();
        for (unsigned core = 0; core < CORES; ++core)
        {
            slots[core].active = active;
            Publish(slots[core].command, currentGeneration);
        }
        Execute(0, currentGeneration, currentGeneration - 1);

        for (unsigned core = 0; core < CORES; ++core)
        {
            while (Load(slots[core].done) != currentGeneration)
            {
                if (const uint32_t fault = Load(firstFault))
                    ReportFault(fault);
                if (Counter() - graphStart >= timeoutTicks)
                    Fault(4, core);
                Relax();
            }
        }
        ticks += Counter() - graphStart;

        // Completion acknowledgements precede every read, detach and scratch reuse.
        bool pass = mk2_graph_finish(active, ExpectedBarriers);
        if (!pass)
        {
            ++barrierMismatches;
            Print("FAIL: final ggml barrier state gen=%u\n", currentGeneration);
        }
        unsigned completedChunks = 0;
        for (unsigned core = 0; core < CORES; ++core)
        {
            const Slot &slot = slots[core];
            const bool participating = core < active;
            if (participating)
                ++expectedExecutions[core];
            jobs[core] += slot.chunks != 0;
            chunks[core] += slot.chunks;
            completedChunks += slot.chunks;
            if (slot.hw != core || slot.generationError || slot.executions != expectedExecutions[core]
                || (slot.chunks != 0) != participating)
            {
                Print("FAIL: participation core=%u HW=%u gen=%u chunks=%u\n",
                      core, slot.hw, currentGeneration, slot.chunks);
                pass = false;
            }
            if (slot.barriers != (participating ? ExpectedBarriers : 0))
            {
                ++barrierMismatches;
                Print("FAIL: Core %u barrier count=%u gen=%u\n", core, slot.barriers, currentGeneration);
                pass = false;
            }
        }

        if (completedChunks != ExpectedChunks)
        {
            Print("FAIL: matmul chunks=%u expected=%u gen=%u\n",
                  completedChunks, ExpectedChunks, currentGeneration);
            pass = false;
        }

        for (size_t i = 0; i < sizeof scratch; ++i)
        {
            if (i == GuardSize)
                i += plan.work_size;
            if (scratch[i] != GuardByte)
            {
                ++scratchMismatches;
                Print("FAIL: work buffer guard byte=%u gen=%u\n", static_cast<unsigned>(i), currentGeneration);
                pass = false;
                break;
            }
        }

        if (&test == &tests[1])
        {
            for (unsigned i = 0; i < Elements; ++i)
            {
                ggml_fp16_t packed;
                std::memcpy(&packed, plan.work_data + i * sizeof packed, sizeof packed);
                if (packed != ggml_fp32_to_fp16(Input(i, 11)))
                {
                    ++scratchMismatches;
                    Print("FAIL: FP16 scratch element=%u gen=%u\n", i, currentGeneration);
                    pass = false;
                    break;
                }
            }
        }

        auto *output = static_cast<const float *>(test.output->data);
        for (unsigned i = 0; i < Elements; ++i)
        {
            if (active == 1 && iteration == 0)
                test.baseline[i] = output[i];
            if (!(std::fabs(output[i] - test.reference[i]) <= Tolerance)
                || !(std::fabs(output[i] - test.baseline[i]) <= Tolerance))
            {
                ++mismatches;
                Print("FAIL: %s output index=%u gen=%u\n", test.name, i, currentGeneration);
                pass = false;
                break;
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
    uint64_t frequency{};
    uint32_t expectedExecutions[CORES]{};
    unsigned mismatches{};
    unsigned barrierMismatches{};
    unsigned scratchMismatches{};
    unsigned timeouts{};
};

Kernel *console{};

[[noreturn]] void ReportFault(uint32_t code)
{
    console->PrintFault(code);
}

} // namespace

extern "C" void mk2_note_chunk(unsigned logical)
{
    const unsigned hw = HardwareCore();
    if (hw != logical)
        Fault(3, logical);
    ++slots[hw].chunks;
}

extern "C" void mk2_note_barrier()
{
    ++slots[HardwareCore()].barriers;
}

extern "C" void mk2_poll_barrier(unsigned phase, unsigned arrived, unsigned expected)
{
    if (const uint32_t fault = Load(firstFault))
    {
        if (HardwareCore() == 0)
            ReportFault(fault);
        Park();
    }
    if (Counter() - graphStart >= timeoutTicks)
        Fault(1, phase, arrived, expected);
}

extern "C" void mk2_check_abort(const char *, unsigned line)
{
    const unsigned hw = HardwareCore();
    if (hw < CORES && Load(slots[hw].inGraph))
        Fault(2, line);
}

int main()
{
    Kernel kernel;
    console = &kernel;
    kernel.Run();
    Park();
}
