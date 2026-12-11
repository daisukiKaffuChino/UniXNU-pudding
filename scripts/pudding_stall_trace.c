/*
 * Pudding (Xiaomi 17, SM8850, iPadOS 17.7.11 21H461) read-only mid-stall thread sampler.
 *
 * Triggered 2.0 s after swaps W2 and W4 (middle of the observed 5.000 s inter-swap stall)
 * on a delayed thread_call worker thread. Snapshots backboardd and SpringBoard threads
 * under try-locks, releases all locks + restores interrupts, then resolves user FP frames,
 * dyld shared-cache slide, and Mach IPC receiver peers into the persistent UFS log.
 */
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/simple_lock.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <kern/misc_protos.h>
#include <machine/machine_routines.h>
#include <arm/thread.h>
#include <vm/vm_map.h>
#if __has_include(<vm/vm_map_xnu.h>)
#include <vm/vm_map_xnu.h>
#endif
#include <ipc/ipc_space.h>
#include <ipc/ipc_port.h>
#include <kdp/kdp_dyld.h>
#include <string.h>

struct proc;
typedef struct proc *proc_t;

extern proc_t proc_find(int pid);
extern int proc_rele(proc_t p);
extern task_t proc_task(proc_t p);
extern void proc_name(int pid, char *buf, int size);
extern void pudding_fbcon_mark(const char *text);
extern void pudding_log_pump(void);
extern volatile uint32_t native_legacy_swap_accepted_count;
extern volatile uint64_t native_legacy_copy_n;

void pudding_stall_trace_schedule(uint32_t swap_num);
void pudding_stall_trace_arm_wallclock(void);

#define ST_MAX_THREADS 48u
#define ST_MAX_FRAMES  4u

struct st_snap {
	uint32_t index;
	uint64_t tid;
	uint32_t state;
	uint32_t hint;
	int32_t pri;
	uint32_t cs;
	uint64_t wait_event;
	uint64_t continuation;
	uint64_t klr;
	uint64_t pc;
	uint64_t lr;
	uint64_t fp;
	uint64_t trap;
	uint64_t x0;
	uint64_t x1;
	uint64_t x2;
	uint64_t x3;
	bool has_user;
};

static volatile uint32_t st_busy;
static volatile uint32_t st_scheduled_mask;
static struct st_snap st_snaps[ST_MAX_THREADS];

static inline uint64_t
st_strip_ptr(uint64_t val)
{
	return val & 0x00007fffffffffffULL;
}

static inline bool
st_valid_user_addr(uint64_t addr)
{
	return addr >= 0x100000000ULL && addr < 0x00007ffffffff000ULL;
}

static void
st_sample_task(task_t task, int pid, const char *name, char tag)
{
	if (!task || !ml_get_interrupts_enabled()) {
		return;
	}
	if (!task_lock_try(task)) {
		char line[96];
		snprintf(line, sizeof(line), "[PUSTALL] %s[%d] task_lock busy\n", name, pid);
		pudding_fbcon_mark(line);
		return;
	}
	vm_map_t map = task->map;
	if (!map) {
		task_unlock(task);
		return;
	}
	vm_map_reference(map);
	ipc_space_t space = task->itk_space;
	if (space) {
		is_reference(space);
	}
	uint64_t aii_addr = task_get_all_image_info_addr(task);
	uint32_t total_threads = (uint32_t)task->thread_count;
	uint32_t count = 0;
	uint32_t visited = 0;
	uint32_t lock_busy = 0;
	thread_t thread = THREAD_NULL;
	queue_iterate(&task->threads, thread, thread_t, task_threads) {
		if (visited >= ST_MAX_THREADS) {
			break;
		}
		++visited;
		bool irq = ml_set_interrupts_enabled(false);
		if (!simple_lock_try(&thread->sched_lock, &thread_lck_grp)) {
			++lock_busy;
			ml_set_interrupts_enabled(irq);
			continue;
		}
		struct st_snap *s = &st_snaps[count++];
		memset(s, 0, sizeof(*s));
		s->index = visited;
		s->tid = thread->thread_id;
		s->state = (uint32_t)thread->state;
		s->hint = (uint32_t)thread->block_hint;
		s->pri = (int32_t)thread->sched_pri;
		s->cs = thread->c_switch;
		s->wait_event = thread->wait_event
		    ? (uint64_t)VM_KERNEL_UNSLIDE_OR_PERM((vm_offset_t)thread->wait_event) : 0ULL;
		s->continuation = thread->continuation
		    ? (uint64_t)VM_KERNEL_UNSLIDE_OR_PERM((vm_offset_t)thread->continuation) : 0ULL;
		if (thread->kernel_stack) {
			thread_kernel_state_t ks = thread_get_kernel_state(thread);
			if (ks && ks->machine.ss.lr) {
				s->klr = (uint64_t)VM_KERNEL_UNSLIDE(ks->machine.ss.lr);
			}
		}
		arm_saved_state_t *upcb = thread->machine.upcb;
		if (upcb && is_saved_state64(upcb)) {
			s->has_user = true;
			s->pc = st_strip_ptr((uint64_t)get_saved_state_pc(upcb));
			s->lr = st_strip_ptr((uint64_t)get_saved_state_lr(upcb));
			s->fp = st_strip_ptr((uint64_t)get_saved_state_fp(upcb));
			s->trap = (uint64_t)get_saved_state_reg(upcb, 16);
			s->x0 = (uint64_t)get_saved_state_reg(upcb, 0);
			s->x1 = (uint64_t)get_saved_state_reg(upcb, 1);
			s->x2 = (uint64_t)get_saved_state_reg(upcb, 2);
			s->x3 = (uint64_t)get_saved_state_reg(upcb, 3);
		}
		thread_unlock(thread);
		ml_set_interrupts_enabled(irq);
	}
	task_unlock(task);

	uint64_t cache_slide = 0;
	uint64_t main_img = 0;
	if (st_valid_user_addr(aii_addr)) {
		struct user64_dyld_all_image_infos aii;
		memset(&aii, 0, sizeof(aii));
		if (vm_map_read_user(map, aii_addr, &aii, sizeof(aii)) == KERN_SUCCESS ||
		    vm_map_read_user(map, aii_addr, &aii, 64) == KERN_SUCCESS) {
			cache_slide = aii.sharedCacheSlide;
			if (aii.infoArrayCount > 0 && st_valid_user_addr(aii.infoArray)) {
				uint64_t img0[3] = {0, 0, 0};
				if (vm_map_read_user(map, aii.infoArray, img0, sizeof(img0)) == KERN_SUCCESS) {
					main_img = img0[0];
				}
			}
		}
	}

	char hdr[160];
	snprintf(hdr, sizeof(hdr),
	    "[PUSTALL] %s[%d] thr=%u snap=%u busy=%u slide=0x%llx img=0x%llx\n",
	    name, pid, total_threads, count, lock_busy,
	    (unsigned long long)cache_slide, (unsigned long long)main_img);
	pudding_fbcon_mark(hdr);

	uint32_t idle_wq = 0;
	uint32_t emitted = 0;
	const uint32_t limit = (tag == 'B') ? 28u : ((tag == 'S') ? 22u : 14u);
	for (uint32_t i = 0; i < count; ++i) {
		const struct st_snap *s = &st_snaps[i];
		/* Collapse idle pthread workqueue parked threads (trap 368 __workq_kernreturn with no user FP). */
		if (s->index > 1u && s->has_user && s->trap == 368ULL && s->fp == 0ULL) {
			++idle_wq;
			continue;
		}
		if (emitted >= limit) {
			continue;
		}
		int peer = -1;
		char peer_name[16];
		peer_name[0] = '\0';
		if (space && s->has_user && (s->trap == (uint64_t)-47LL) && ((uint32_t)s->x3 != 0u)) {
			ipc_port_t port = IP_NULL;
			if (ipc_port_translate_send(space, (mach_port_name_t)(uint32_t)s->x3, &port) == KERN_SUCCESS) {
				peer = (int)ipc_port_get_receiver_task_locked(port, NULL);
				ip_mq_unlock(port);
				if (peer > 0) {
					proc_name(peer, peer_name, (int)sizeof(peer_name));
				}
			}
		}
		uint64_t frames[ST_MAX_FRAMES] = {0, 0, 0, 0};
		uint64_t fp = s->fp;
		for (uint32_t f = 0; f < ST_MAX_FRAMES && st_valid_user_addr(fp) && !(fp & 7ULL); ++f) {
			uint64_t pair[2] = {0, 0};
			if (vm_map_read_user(map, fp, pair, sizeof(pair)) != KERN_SUCCESS) {
				break;
			}
			uint64_t next_fp = st_strip_ptr(pair[0]);
			uint64_t ret_pc = st_strip_ptr(pair[1]);
			if (!ret_pc) {
				break;
			}
			frames[f] = ret_pc;
			if (next_fp <= fp || (next_fp - fp) >= 0x100000ULL) {
				break;
			}
			fp = next_fp;
		}
		char row[256];
		snprintf(row, sizeof(row),
		    "[PUSTALL] %c#%u tid=%llx st=%x h=%u pri=%d cs=%u ev=%llx ct=%llx klr=%llx tr=%lld p=%d(%s) pc=%llx lr=%llx f=%llx,%llx,%llx,%llx\n",
		    tag, s->index, (unsigned long long)s->tid, s->state, s->hint, s->pri, s->cs,
		    (unsigned long long)s->wait_event, (unsigned long long)s->continuation,
		    (unsigned long long)s->klr, (long long)(int64_t)s->trap, peer, peer_name,
		    (unsigned long long)s->pc, (unsigned long long)s->lr,
		    (unsigned long long)frames[0], (unsigned long long)frames[1],
		    (unsigned long long)frames[2], (unsigned long long)frames[3]);
		pudding_fbcon_mark(row);
		++emitted;
	}
	if (idle_wq > 0u) {
		char sum[96];
		snprintf(sum, sizeof(sum), "[PUSTALL] %s[%d] collapsed_idle_wq=%u\n", name, pid, idle_wq);
		pudding_fbcon_mark(sum);
	}
	if (space) {
		is_release(space);
	}
	vm_map_deallocate(map);
}

static void
st_find_and_sample(const char *target_name, char tag)
{
	task_t found_task = TASK_NULL;
	int found_pid = -1;
	for (int pid = 2; pid < 512; ++pid) {
		proc_t p = proc_find(pid);
		if (!p) {
			continue;
		}
		const char *nm = proc_best_name(p);
		if (nm && strcmp(nm, target_name) == 0) {
			task_t t = proc_task(p);
			if (t) {
				task_reference(t);
				found_task = t;
				found_pid = pid;
			}
			proc_rele(p);
			break;
		}
		proc_rele(p);
	}
	if (found_task) {
		st_sample_task(found_task, found_pid, target_name, tag);
		task_deallocate(found_task);
	} else {
		char line[96];
		snprintf(line, sizeof(line), "[PUSTALL] %s not found\n", target_name);
		pudding_fbcon_mark(line);
	}
}

struct st_top_entry {
	int pid;
	uint32_t thr;
	uint64_t cs;
	char name[16];
};

static void
st_dump_top_cs(void)
{
	struct st_top_entry top[6];
	memset(top, 0, sizeof(top));
	for (int pid = 1; pid < 512; ++pid) {
		proc_t p = proc_find(pid);
		if (!p) {
			continue;
		}
		task_t t = proc_task(p);
		char nm[16];
		const char *bn = proc_best_name(p);
		strlcpy(nm, bn ? bn : "?", sizeof(nm));
		if (t) {
			task_reference(t);
		}
		proc_rele(p);
		if (!t) {
			continue;
		}
		uint64_t sum_cs = 0;
		uint32_t nth = 0;
		if (task_lock_try(t)) {
			nth = (uint32_t)t->thread_count;
			thread_t th = THREAD_NULL;
			uint32_t lim = 0;
			queue_iterate(&t->threads, th, thread_t, task_threads) {
				if (++lim > 128u) {
					break;
				}
				sum_cs += (uint64_t)th->c_switch;
			}
			task_unlock(t);
		}
		task_deallocate(t);
		if (sum_cs == 0ULL) {
			continue;
		}
		for (int i = 0; i < 6; ++i) {
			if (sum_cs > top[i].cs) {
				for (int j = 5; j > i; --j) {
					top[j] = top[j - 1];
				}
				top[i].pid = pid;
				top[i].thr = nth;
				top[i].cs = sum_cs;
				strlcpy(top[i].name, nm, sizeof(top[i].name));
				break;
			}
		}
	}
	char line[256];
	int pos = snprintf(line, sizeof(line), "[PUSTALL] TOP:");
	for (int i = 0; i < 6 && top[i].pid > 0 && pos > 0 && pos < (int)sizeof(line) - 40; ++i) {
		pos += snprintf(line + pos, sizeof(line) - (size_t)pos,
		    " %s[%d](%u:%llu)", top[i].name, top[i].pid, top[i].thr,
		    (unsigned long long)top[i].cs);
	}
	if (pos > 0 && pos < (int)sizeof(line) - 2) {
		line[pos++] = '\n';
		line[pos] = '\0';
	}
	pudding_fbcon_mark(line);
}

static void
pudding_stall_trace_worker(void *param0, void *param1 __unused)
{
	uint32_t mode = (uint32_t)(uintptr_t)param0;
	if (__atomic_exchange_n(&st_busy, 1u, __ATOMIC_ACQUIRE) != 0u) {
		return;
	}
	uint32_t sw = native_legacy_swap_accepted_count;
	uint64_t cp = native_legacy_copy_n;
	char banner[128];
	if (mode >= 1000u) {
		snprintf(banner, sizeof(banner),
		    "[PUSTALL] === wallclock +%us (swaps=%u copies=%llu) ===\n",
		    mode - 1000u, sw, (unsigned long long)cp);
	} else {
		snprintf(banner, sizeof(banner),
		    "[PUSTALL] === mid-stall after W%u +2.0s (swaps=%u copies=%llu) ===\n",
		    mode, sw, (unsigned long long)cp);
	}
	pudding_fbcon_mark(banner);
	st_dump_top_cs();
	if (mode < 1000u) {
		st_find_and_sample("backboardd", 'B');
		st_find_and_sample("SpringBoard", 'S');
	} else if (sw < 2u) {
		st_find_and_sample("backboardd", 'B');
		st_find_and_sample("SpringBoard", 'S');
		st_find_and_sample("PosterBoard", 'P');
		st_find_and_sample("installd", 'I');
		st_find_and_sample("lsd", 'L');
		st_find_and_sample("pkd", 'K');
	}
	pudding_log_pump();
	__atomic_store_n(&st_busy, 0u, __ATOMIC_RELEASE);
}

void
pudding_stall_trace_schedule(uint32_t swap_num)
{
	uint32_t bit = (swap_num == 2u) ? 1u : ((swap_num == 4u) ? 2u : 0u);
	if (!bit) {
		return;
	}
	if ((__atomic_fetch_or(&st_scheduled_mask, bit, __ATOMIC_ACQ_REL) & bit) != 0u) {
		return;
	}
	uint64_t deadline = 0;
	clock_interval_to_deadline(2u, 1000000000u, &deadline);
	thread_call_func_delayed(pudding_stall_trace_worker, (void *)(uintptr_t)swap_num, deadline);
}

void
pudding_stall_trace_arm_wallclock(void)
{
	if ((__atomic_fetch_or(&st_scheduled_mask, 4u, __ATOMIC_ACQ_REL) & 4u) != 0u) {
		return;
	}
	uint64_t d1 = 0, d2 = 0;
	clock_interval_to_deadline(95u, 1000000000u, &d1);
	clock_interval_to_deadline(165u, 1000000000u, &d2);
	thread_call_func_delayed(pudding_stall_trace_worker, (void *)(uintptr_t)1095u, d1);
	thread_call_func_delayed(pudding_stall_trace_worker, (void *)(uintptr_t)1165u, d2);
}
