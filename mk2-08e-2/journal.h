#pragma once

#include <cerrno>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <sys/stat.h>

namespace autobench
{
constexpr unsigned Order[] = {1, 2, 4, 2, 4, 1, 4, 1, 2};
constexpr unsigned Runs = sizeof Order / sizeof Order[0];
constexpr const char *Header =
    "run_id,sequence,cores,load_ms,whisper_full_ms,encoder_ms,decoder_ms,rtf,text_match,status";

struct Journal
{
    const char *path;
    uint64_t runId = 1;
    bool needsHeader = true;

    bool Open()
    {
        struct stat info{};
        if (stat(path, &info) != 0)
            return errno == ENOENT;
        if (!S_ISREG(info.st_mode))
            return false;
        if (info.st_size == 0)
            return true;

        std::ifstream input(path, std::ios::binary);
        std::string line;
        if (!std::getline(input, line) || input.eof() || line != Header)
            return false;

        uint64_t previousId = 0;
        unsigned previousSequence = 0;
        while (std::getline(input, line))
        {
            if (input.eof())
                return false; // A power-loss fragment must be archived as-is.
            std::istringstream fields(line);
            uint64_t id;
            unsigned sequence, cores;
            double load, elapsed, encoder, decoder, rtf;
            auto delimiter = [&] { return fields.get() == ','; };
            if (!(fields >> id) || !delimiter() || !(fields >> sequence) || !delimiter() ||
                !(fields >> cores) || !delimiter() || !(fields >> load) || !delimiter() ||
                !(fields >> elapsed) || !delimiter() || !(fields >> encoder) || !delimiter() ||
                !(fields >> decoder) || !delimiter() || !(fields >> rtf) || !delimiter())
                return false;

            std::string outcome;
            std::getline(fields, outcome);
            if (!id || sequence < 1 || sequence > Runs || cores != Order[sequence - 1] ||
                !(load >= 0 && elapsed > 0 && encoder >= 0 && decoder >= 0 && rtf > 0) ||
                outcome != "1,ok" || id < previousId ||
                sequence != (id == previousId ? previousSequence + 1 : 1))
                return false;
            previousId = id;
            previousSequence = sequence;
        }

        if (input.bad() || !input.eof() || previousId == std::numeric_limits<uint64_t>::max())
            return false;
        needsHeader = false;
        runId = previousId + 1;
        return true;
    }

    bool Record(unsigned sequence, uint64_t loadUs, uint64_t elapsedUs,
                int64_t encoderUs, int64_t decoderUs, size_t samples)
    {
        std::ofstream output(path, std::ios::binary | std::ios::app);
        if (!output)
            return false;
        if (needsHeader)
            output << Header << '\n';
        output << runId << ',' << sequence << ',' << Order[sequence - 1] << ','
               << std::fixed << std::setprecision(3) << loadUs / 1000.0 << ','
               << elapsedUs / 1000.0 << ',' << encoderUs / 1000.0 << ','
               << decoderUs / 1000.0 << ',' << std::setprecision(6)
               << elapsedUs * 16000.0 / (samples * 1000000.0) << ",1,ok\n";
        output.flush();
        output.close();
        if (!output)
            return false;
        needsHeader = false;
        return true;
    }
};
} // namespace autobench
