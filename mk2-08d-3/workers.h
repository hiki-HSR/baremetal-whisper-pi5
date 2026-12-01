#pragma once

#include <circle/multicore.h>
#include <cstdint>
#include <iosfwd>

inline unsigned HardwareCore()
{
    uint64_t value;
    asm volatile("mrs %0, mpidr_el1" : "=r"(value));
    return (value >> 8) & 0xff;
}

class CPhysicalWorkers final : public CMultiCoreSupport
{
public:
    CPhysicalWorkers();
    void Run(unsigned core) override;
    bool Verify() const;
    bool Stop() const;
    static void WriteStats(std::ostream &stream);
    static bool BothWorked();
};
