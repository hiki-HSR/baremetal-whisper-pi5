#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void mk2_worker_compute(unsigned core);
void mk2_start_graph(unsigned cores);
int mk2_join_graph(unsigned cores, unsigned phases);
void mk2_enter_node(unsigned core, int node);
void mk2_note_chunk(unsigned core);
void mk2_barrier_arrive(unsigned phase);
void mk2_barrier_check(unsigned phase, unsigned cores);
void mk2_barrier_wait(unsigned phase, unsigned arrived, uint64_t *start);
void mk2_worker_abort(const char *file, unsigned line);
void mk2_worker_runtime(const char *name);

#ifdef __cplusplus
}
#endif
