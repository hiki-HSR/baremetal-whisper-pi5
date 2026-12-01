#include "workers.h"
#include "bridge.h"

#include <circle/logger.h>
#include <cerrno>
#include <ostream>

namespace
{
constexpr unsigned WorkerTimeout = 10;
constexpr unsigned StopCommand = UINT32_MAX;

struct alignas(64) Slot
{
    unsigned ready{};
    unsigned command{};
    unsigned done{};
    unsigned stopped{};
    int node{};
    unsigned phases{};
    unsigned nodes{};
    unsigned chunks{};
    const int *errnoAddress{};
};
static_assert(sizeof(Slot) == 64);
static_assert(__atomic_always_lock_free(sizeof(unsigned), nullptr));

struct Failure
{
    const char *name{};
    unsigned detail{};
};

struct Totals
{
    uint64_t graphs{};
    uint64_t nodes{};
    uint64_t chunks{};
    uint64_t phases{};
};

Slot slots[CORES];
Totals totals[CORES];
Failure failures[CORES];
unsigned faultCore{};
unsigned generation{};
unsigned syncErrors{};
uint64_t frequency{};

uint64_t Counter()
{
    uint64_t value;
    asm volatile("isb; mrs %0, cntvct_el0" : "=r"(value) :: "memory");
    return value;
}

void Relax()
{
    asm volatile("yield" ::: "memory");
}

[[noreturn]] void Park()
{
    for (;;)
        asm volatile("wfe" ::: "memory");
}

template <class T> T Load(const T &value)
{
    return __atomic_load_n(&value, __ATOMIC_ACQUIRE);
}

template <class T> void Publish(T &value, T next)
{
    __atomic_store_n(&value, next, __ATOMIC_RELEASE);
}

[[noreturn]] void Report()
{
    const unsigned core = Load(faultCore) - 1;
    const Failure &failure = failures[core];
    CLogger::Get()->Write("08d-4", LogError, "%s: HW=%u graph=%u detail=%u; buffers retained",
                         failure.name, core, generation, failure.detail);
    for (unsigned peer = 0; peer < CORES; ++peer)
        CLogger::Get()->Write("08d-4", LogError, "Core %u node=%d phases=%u command=%u done=%u",
                             peer, Load(slots[peer].node), Load(slots[peer].phases),
                             Load(slots[peer].command), Load(slots[peer].done));
    Park();
}

[[noreturn]] void Fault(const char *name, unsigned detail)
{
    const unsigned core = HardwareCore();
    if (core >= CORES)
        Park();
    failures[core] = { name, detail };
    unsigned empty = 0;
    __atomic_compare_exchange_n(&faultCore, &empty, core + 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    if (core == 0)
        Report();
    Park();
}

void CheckFault()
{
    if (Load(faultCore))
    {
        if (HardwareCore() == 0)
            Report();
        Park();
    }
}

bool WaitFor(const unsigned &word, unsigned expected, unsigned seconds)
{
    const uint64_t start = Counter();
    while (Load(word) != expected)
    {
        CheckFault();
        if (Counter() - start >= frequency * seconds)
            return false;
        Relax();
    }
    return true;
}
} // namespace

CPhysicalWorkers::CPhysicalWorkers() : CMultiCoreSupport(CMemorySystem::Get()) {}

void CPhysicalWorkers::Run(unsigned core)
{
    Slot &slot = slots[core];
    const unsigned hardware = HardwareCore();
    if (hardware == core)
        slot.errnoAddress = &errno;
    Publish(slot.ready, hardware + 1);
    if (hardware != core)
        Park();

    unsigned previous = 0;
    for (;;)
    {
        CheckFault();
        const unsigned command = Load(slot.command);
        if (command == previous)
        {
            Relax();
            continue;
        }
        if (command == StopCommand)
        {
            Publish(slot.stopped, 1u);
            Park();
        }
        if (command < previous)
            Fault("nonmonotonic worker command", command);
        mk2_worker_compute(core);
        previous = command;
        Publish(slot.done, command);
    }
}

bool CPhysicalWorkers::Verify() const
{
    asm volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    if (!frequency || HardwareCore() != 0)
        return false;
    CLogger::Get()->Write("08d-4", LogNotice, "Core 0 HW=0");
    for (unsigned core = 1; core < CORES; ++core)
    {
        if (!WaitFor(slots[core].ready, core + 1, 2))
        {
            CLogger::Get()->Write("08d-4", LogError, "Core %u startup / ID mismatch (ready=%u)",
                                  core, Load(slots[core].ready));
            return false;
        }
        CLogger::Get()->Write("08d-4", LogNotice, "Core %u HW=%u (worker)", core,
                              Load(slots[core].ready) - 1);
        const int *address = slots[core].errnoAddress;
        if (!address || address == &errno)
        {
            CLogger::Get()->Write("08d-4", LogError, "Core %u errno isolation failed", core);
            return false;
        }
        for (unsigned peer = 1; peer < core; ++peer)
        {
            if (address == slots[peer].errnoAddress)
            {
                CLogger::Get()->Write("08d-4", LogError, "Core %u and %u share errno", peer, core);
                return false;
            }
        }
    }
    return true;
}

bool CPhysicalWorkers::Stop() const
{
    for (unsigned core = 1; core < CORES; ++core)
        Publish(slots[core].command, StopCommand);
    bool stopped = true;
    for (unsigned core = 1; core < CORES; ++core)
    {
        if (!WaitFor(slots[core].stopped, 1, 2))
        {
            CLogger::Get()->Write("08d-4", LogError, "Core %u shutdown timeout", core);
            stopped = false;
        }
    }
    return stopped;
}

void CPhysicalWorkers::WriteStats(std::ostream &stream)
{
    for (unsigned core = 0; core < CORES; ++core)
    {
        const Totals &total = totals[core];
        stream << "Core " << core << " HW=" << (core == 0 ? HardwareCore() : Load(slots[core].ready) - 1) << " graphs=" << total.graphs
               << " node visits=" << total.nodes << " matmul chunks=" << total.chunks
               << " barrier phases=" << total.phases << '\n';
    }
    stream << "Synchronization errors: " << syncErrors << '\n';
}

bool CPhysicalWorkers::AllWorked()
{
    for (const auto &total : totals)
        if (!total.chunks)
            return false;
    return !syncErrors;
}

extern "C" void mk2_start_graph(unsigned cores)
{
    if (++generation == StopCommand)
        Fault("generation exhausted", generation);
    for (unsigned core = 0; core < cores; ++core)
    {
        Slot &slot = slots[core];
        slot.node = -1;
        slot.phases = 0;
        slot.nodes = 0;
        slot.chunks = 0;
    }
    for (unsigned core = 1; core < cores; ++core)
        Publish(slots[core].command, generation);
}

extern "C" int mk2_join_graph(unsigned cores, unsigned phases)
{
    for (unsigned core = 1; core < cores; ++core)
        if (!WaitFor(slots[core].done, generation, WorkerTimeout))
            Fault("worker completion timeout (target core)", core);
    bool valid = true;
    for (unsigned core = 0; core < cores; ++core)
    {
        const Slot &slot = slots[core];
        Totals &total = totals[core];
        ++total.graphs;
        total.nodes += slot.nodes;
        total.chunks += slot.chunks;
        total.phases += slot.phases;
        valid = valid && slot.phases == phases && slot.nodes == slots[0].nodes;
    }
    if (!valid)
    {
        ++syncErrors;
        CLogger::Get()->Write("08d-4", LogError, "Graph %u completion counters mismatch", generation);
    }
    return valid;
}

extern "C" void mk2_enter_node(unsigned core, int node)
{
    if (HardwareCore() != core)
        Fault("logical / hardware core mismatch", core);
    Publish(slots[core].node, node);
    ++slots[core].nodes;
}

extern "C" void mk2_note_chunk(unsigned core)
{
    ++slots[core].chunks;
}

extern "C" void mk2_barrier_arrive(unsigned phase)
{
    Slot &slot = slots[HardwareCore()];
    if (Load(slot.phases) != phase)
        Fault("barrier arrival phase mismatch", phase);
    Publish(slot.phases, phase + 1);
}

extern "C" void mk2_barrier_check(unsigned phase, unsigned cores)
{
    const int node = Load(slots[0].node);
    for (unsigned core = 0; core < cores; ++core)
    {
        if (Load(slots[core].node) != node || Load(slots[core].phases) != phase + 1)
            Fault("barrier peers disagree", phase);
    }
}

extern "C" void mk2_barrier_wait(unsigned phase, unsigned, uint64_t *start)
{
    CheckFault();
    const uint64_t now = Counter();
    if (!*start)
        *start = now;
    else if (now - *start >= frequency * WorkerTimeout)
        Fault("barrier timeout", phase);
}

extern "C" void mk2_worker_abort(const char *file, unsigned line)
{
    if (HardwareCore() != 0)
        Fault(file, line);
}

extern "C" void mk2_worker_runtime(const char *name)
{
    if (HardwareCore() != 0)
        Fault(name, 0);
}
