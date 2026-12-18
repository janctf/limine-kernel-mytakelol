#include "sched.h"
#include <stddef.h>
#include "gdt/gdt.h"
#include "mm/pmm.h"
#include <stdbool.h>
#include "requests/requests.h"
#include "mm/vmm.h"
#include "usermode/usermode.h"
#include "kmalloc/kmalloc.h"
#include "timer/timer.h"
#include "kstd/memory.h"
#include "terminal/terminal.h"
_Static_assert(offsetof(struct thread_context, rip) == 120,
		"thread context register offsets must match switch.s");
_Static_assert(offsetof(struct thread_context, rsp) == 144,
		"thread context stack offset must match switch.s");
_Static_assert(sizeof(struct thread_context) == 160,
		"thread context size must match switch.s");
_Static_assert(offsetof(struct interrupt_frame, rip) == 136,
		"interrupt frame offsets must match stub.asm");
_Static_assert(offsetof(struct interrupt_frame, rsp) == 160,
		"interrupt stack offset must match stub.asm");
_Static_assert(sizeof(struct interrupt_frame) == 176,
		"interrupt frame size must match stub.asm");

void sleep_thread(void){
	for(;;)
		__asm__ volatile("sti;hlt");

}

uint64_t ticks = 0;
struct thread* current_thread = NULL;
struct thread* idle_thread = NULL;
uint64_t next_id = 0;
struct thread* thread_list = NULL;


void sched_add_thread(struct thread* t) {
	if (!t) {
		return;
	}
	uint64_t flags;
	asm volatile("pushfq; popq %0; cli" : "=r"(flags) : : "memory");

	if (!thread_list) {
		t->next = t;
		t->prev = t;
		thread_list = t;
	} else {
		struct thread* anchor = current_thread ? current_thread : thread_list;
		t->next = anchor->next;
		t->prev = anchor;
		anchor->next->prev = t;
		anchor->next = t;
	}
	asm volatile("pushq %0; popfq" : : "r"(flags) : "memory", "cc");
}

struct thread* thread_create(void (*entry)(void),uint64_t cr3, bool isuser, uint64_t user_rsp){
	void* kstack = kmalloc(KSTACK_SIZE);

	uint64_t phys = vmm_get_phys((uint64_t)kstack,0);
	if(!phys){
		kfree(kstack);
		return NULL;
	}
	uint8_t* base = (uint8_t*)(kstack);
	struct thread* t = (struct thread*)(base +KSTACK_SIZE -sizeof(struct thread));
	memset(t, 0, sizeof(struct thread));
	t->kstack_base = base;
	t->kstack_top = ((uint64_t)t) & ~0xFULL;
	t->tid = next_id;
	next_id++;
	t->cr3 = cr3;
	t->execution_state = READY;

	t->context.rip = (uint64_t)entry;
	t->context.rflags = 0x202;


	if (isuser) {
		t->context.rsp = user_rsp;
		t->context.cs  = 0x18 | 3;
		t->context.ss  = 0x20 | 3;
	} else {
		t->context.rsp = t->kstack_top - sizeof(uint64_t);
		t->context.cs  = 0x08;
		t->context.ss  = 0x10;
	}
	return t;

}
void sched_init(void) {
	idle_thread = thread_create(sleep_thread, read_cr3(), false, 0);
	if (!idle_thread) {
		return;
	}
	sched_add_thread(idle_thread);
}
void sched_start(void){
	// Keep the timer from interrupting between publishing current_thread and
	// entering its initial context. iretq restores the thread's 0x202 flags.
	__asm__ volatile("cli" ::: "memory");
	struct thread* first = thread_list;
	if (!first) {
		for (;;) {
			__asm__ volatile("sti; hlt" ::: "memory");
		}
	}

	first->execution_state = RUNNING;
	first->quantum_end_tick = ticks + 5;
	current_thread = first;
	gdt_set_rsp0(first->kstack_top);
	__asm__ volatile("movq %0, %%cr3" : : "r"((uint64_t)first->cr3) : "memory");
	timer_schedule(10);
	context_switch(&(first->context));
}

static void save_interrupted_context(struct thread_context* context,
		const struct interrupt_frame* frame) {
	context->r15 = frame->r15;
	context->r14 = frame->r14;
	context->r13 = frame->r13;
	context->r12 = frame->r12;
	context->r11 = frame->r11;
	context->r10 = frame->r10;
	context->r9 = frame->r9;
	context->r8 = frame->r8;
	context->rbp = frame->rbp;
	context->rdi = frame->rdi;
	context->rsi = frame->rsi;
	context->rdx = frame->rdx;
	context->rcx = frame->rcx;
	context->rbx = frame->rbx;
	context->rax = frame->rax;
	context->rip = frame->rip;
	context->cs = frame->cs;
	context->rflags = frame->rflags;
	context->rsp = frame->rsp;
	context->ss = frame->ss;
}

void sched_tick(struct interrupt_frame* frame) {
	ticks++;
	if (!current_thread || !frame) {
		return;
	}
	save_interrupted_context(&current_thread->context, frame);
	if (!idle_thread) {
		return;
	}

	// 1. Wake up any sleeping threads across the entire circular list
	if (thread_list) {
		struct thread* enumerated_thread = thread_list;
		do {
			if (enumerated_thread->execution_state == SLEEPING && enumerated_thread->wake_tick <= ticks) {
				enumerated_thread->execution_state = READY;
			}
			enumerated_thread = enumerated_thread->next;
		} while (enumerated_thread != thread_list);
	}

	// 2. If current_thread is still RUNNING and hasn't reached quantum_end_tick, keep running it
	if (current_thread != idle_thread && current_thread->execution_state == RUNNING) {
		if (ticks < current_thread->quantum_end_tick) {
			return;
		}
		current_thread->execution_state = READY;
	}

	// 3. Pick the next READY thread
	struct thread* next = NULL;
	if (thread_list) {
		struct thread* start = (current_thread != idle_thread) ? current_thread->next : thread_list;
		struct thread* iter = start;
		do {
			if (iter->execution_state == READY) {
				next = iter;
				break;
			}
			iter = iter->next;
		} while (iter != start);
	}

	if (!next) {
		next = idle_thread;
	}

	// 4. Switch to next
	next->execution_state = RUNNING;
	next->quantum_end_tick = ticks + 5;
	current_thread = next;

	gdt_set_rsp0(next->kstack_top);
	__asm__ volatile("movq %0, %%cr3" : : "r"((uint64_t)next->cr3) : "memory");
	timer_schedule(10);
	context_switch(&(next->context));
}

