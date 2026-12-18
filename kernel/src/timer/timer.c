#include "../lapic/lapic_timer.h"
#include "../devices/tsc/tsc.h"
#include "../lapic/lapic.h"
/// Note that this is a blocking wait
/// Dont use this for a scheduler
/// Hardware interrupts can still happen during the wait
/// Triggers vector 32
void sleep(uint64_t ms) {
  if (ms == 0) return;
  uint64_t frequency = tsc_get_freq();
  if (frequency < 1000) return;
  uint64_t interrupt_flags;
  __asm__ volatile("pushfq; pop %0" : "=r"(interrupt_flags));
  set_lapic_timer_vector(32); //Interrupt handler which does nothing
  uint64_t time_in_ticks = ms * (frequency / 1000);
  uint64_t deadline = time_in_ticks + rdtsc();
  unmask_timer(deadline);
  while(rdtsc() <= deadline){
    __asm__ volatile("sti; hlt" ::: "memory");
  }
  if ((interrupt_flags & (1ULL << 9)) == 0) {
    __asm__ volatile("cli" ::: "memory");
  }
}


///Sets the timer to wake up after ms
///Non blocking
///DO use this for a scheduler
///Triggers vector 33
///Hardware interrupts still do whatever they want
void timer_schedule(uint64_t ms){
  set_lapic_timer_vector(33);
  uint64_t time_in_ticks = ms * (tsc_get_freq() / 1000);
  uint64_t deadline = time_in_ticks + rdtsc();
  unmask_timer(deadline);
}
