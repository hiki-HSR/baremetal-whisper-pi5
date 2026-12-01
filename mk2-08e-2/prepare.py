"""Apply the autobench entry point to an isolated copy of the 08E sources."""

import shutil
import sys
from pathlib import Path

stage = Path(sys.argv[1])
project = Path(sys.argv[2])


def replace(path, old, new):
    text = path.read_text()
    if text.count(old) != 1:
        raise SystemExit(f"Unexpected base source in {path}: {old}")
    path.write_text(text.replace(old, new, 1))


path = stage / "kernel.cpp"
source = path.read_text()
start = source.index("void CompareStableText()") if "void CompareStableText()" in source else source.index("bool CompareStableText()")
end = source.index("} // namespace", start)
source = source[:start] + source[end:]
source = source[:source.index("CStdlibApp::TShutdownMode CKernel::Run(void)")]
source = source.replace('extern "C" void mk2_measure_timings(whisper_context *, int64_t *, int64_t *);',
                        'extern "C" void mk2_measure_state_timings(whisper_state *, int64_t *, int64_t *);')
source = source.replace('constexpr const char *OutputPath = "USB:/ECORE.TXT";\n', '')
source = source.replace('constexpr const char *AuditPath = "USB:/ECORES.LOG";\n', '')
source = source.replace('void WriteAudit(std::ostream &stream)', '[[maybe_unused]] void WriteAudit(std::ostream &stream)')
path.write_text(source + '#include "benchmark.inc"\n')

shutil.copyfile(project / "benchmark.inc", stage / "benchmark.inc")
shutil.copyfile(project / "journal.h", stage / "journal.h")
shutil.copyfile(project / "state-timings.patch", stage / "state-timings.patch")
replace(stage / "build.sh", '"$project/bridge.h" "$out/kernel/"',
        '"$project/bridge.h" "$project/benchmark.inc" "$project/journal.h" "$out/kernel/"')
replace(stage / "build.sh", "for symbol in whisper_full whisper_print_timings",
        "for symbol in whisper_full_with_state whisper_init_state whisper_free_state mk2_measure_state_timings")
replace(stage / "build-ggml.sh", 'echo "Whisper compile src/whisper.cpp"',
        'patch --batch --fuzz=0 -d "$whisper/src" -p1 < "$project/state-timings.patch"\n'
        'echo "Whisper compile src/whisper.cpp"')
replace(stage / "workers.h", "    static void WriteStats", "    static bool Idle();\n    static void WriteStats")
replace(stage / "workers.cpp", "void CPhysicalWorkers::WriteStats",
        '''bool CPhysicalWorkers::Idle()
{
    if (Load(faultCore))
        return false;
    for (unsigned core = 1; core < CORES; ++core)
        if (Load(slots[core].command) != Load(slots[core].done))
            return false;
    return true;
}

void CPhysicalWorkers::WriteStats''')

for name in ("reuse-state.patch", "buffer-telemetry.patch"):
    shutil.copyfile(project / name, stage / name)
replace(stage / "build-ggml.sh", 'touch "$out/src/ggml-version.h"',
        'patch --batch --fuzz=0 -d "$out/src" -p1 < "$project/buffer-telemetry.patch"\n'
        'touch "$out/src/ggml-version.h"')
replace(stage / "build-ggml.sh", 'echo "Whisper compile src/whisper.cpp"',
        'patch --batch --fuzz=0 -d "$whisper/src" -p1 < "$project/reuse-state.patch"\n'
        'echo "Whisper compile src/whisper.cpp"')
