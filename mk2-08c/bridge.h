#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ggml_cgraph;
struct ggml_cplan;

bool mk2_graph_prepare(struct ggml_cgraph *, struct ggml_cplan *, unsigned cores, unsigned generation);
void mk2_graph_run(unsigned core);
bool mk2_graph_finish(unsigned cores, unsigned barriers);

void mk2_note_chunk(unsigned core);
void mk2_note_barrier(void);
void mk2_poll_barrier(unsigned phase, unsigned arrived, unsigned expected);
void mk2_check_abort(const char *file, unsigned line);

#ifdef __cplusplus
}
#endif
