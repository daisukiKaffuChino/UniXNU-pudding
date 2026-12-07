/*
 * Pudding (Xiaomi 17, SM8850) osfmk CPU helpers for the SCMI frequency governor:
 *   - pudding_cpu_started(cpu): safe check before cpu_to_processor / thread_bind
 *   - pudding_cpu_idle_mach(cpu): live idle time from recount_processor_usage
 *   - pudding_cpu_recommend(mask): thermal core-offlining via sched_perfcontrol
 */
#include <kern/processor.h>
#include <kern/recount.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>

extern void sched_perfcontrol_update_recommended_cores(uint32_t recommended_cores);

bool pudding_cpu_started(int cpu);
uint64_t pudding_cpu_idle_mach(int cpu);
void pudding_cpu_recommend(uint64_t cores);

bool
pudding_cpu_started(int cpu)
{
	if (cpu < 0 || cpu > ml_get_max_cpu_number()) {
		return false;
	}
	processor_t p = cpu_to_processor(cpu);
	return p != PROCESSOR_NULL && p->state >= PROCESSOR_IDLE && p->state <= PROCESSOR_RUNNING;
}

uint64_t
pudding_cpu_idle_mach(int cpu)
{
	if (!pudding_cpu_started(cpu)) {
		return 0;
	}
	processor_t p = cpu_to_processor(cpu);
	if (p == PROCESSOR_NULL) {
		return 0;
	}
	struct recount_usage usage = {};
	uint64_t idle = 0;
	recount_processor_usage(&p->pr_recount, &usage, &idle);
	return idle;
}

void
pudding_cpu_recommend(uint64_t cores)
{
	uint32_t mask = (uint32_t)(cores & 0xffu) | 1u; /* never offline CPU 0 */
	sched_perfcontrol_update_recommended_cores(mask);
}
