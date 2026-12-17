// SPDX-License-Identifier: GPL-3.0-or-later

// thread_create_running and thread_terminate: a thread of no pthread, started at a state the
// caller gives, and ended by another thread. An app's obfuscation runtime (Netflix's
// NFWebCrypto) makes one to read the system with and ends it, and goes on with what it read.
// The thread has no TSD, so it calls nothing: it says it runs and spins until it is ended.

#include <mach/mach.h>
#include <mach/thread_act.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "abi.h"

static _Atomic int started;

static __attribute__((noreturn)) void raw_entry(void) {
  atomic_store_explicit(&started, 1, memory_order_release);
  for (;;) __asm__ volatile("yield");
}

static char stacks[2][65536] __attribute__((aligned(16)));

// The state given in `flavor` (ARM_THREAD_STATE64, or ARM_THREAD_STATE carrying it after its
// header), `short_by` words short of its count.
static kern_return_t create(thread_state_flavor_t flavor, mach_msg_type_number_t short_by, int stack,
                            thread_act_t* t) {
  arm_unified_thread_state_t u;
  memset(&u, 0, sizeof u);
  arm_thread_state64_set_pc_fptr(u.ts_64, &raw_entry);
  arm_thread_state64_set_sp(u.ts_64, (uintptr_t)(stacks[stack] + sizeof stacks[stack]));
  if (flavor == ARM_THREAD_STATE) {
    u.ash.flavor = ARM_THREAD_STATE64;
    u.ash.count = ARM_THREAD_STATE64_COUNT;
    return thread_create_running(mach_task_self(), flavor, (thread_state_t)&u,
                                 ARM_UNIFIED_THREAD_STATE_COUNT - short_by, t);
  }
  return thread_create_running(mach_task_self(), flavor, (thread_state_t)&u.ts_64,
                               ARM_THREAD_STATE64_COUNT - short_by, t);
}

static void run(const char* name, thread_state_flavor_t flavor, int stack) {
  char key[96];
  thread_act_t t = MACH_PORT_NULL;
  atomic_store(&started, 0);
  kern_return_t kr = create(flavor, 0, stack, &t);
  snprintf(key, sizeof key, "create with %s", name);
  REC(key, "kr=%d port=%s", kr, t ? "named" : "null");
  if (kr) return;
  while (!atomic_load_explicit(&started, memory_order_acquire)) sched_yield();
  snprintf(key, sizeof key, "%s thread runs", name);
  REC(key, "yes");
  // The libsystem stub moves the send right into the request: the name is gone after.
  kr = thread_terminate(t);
  snprintf(key, sizeof key, "terminate %s thread", name);
  REC(key, "kr=%d", kr);
  mach_port_type_t type = 0;
  kr = mach_port_type(mach_task_self(), t, &type);
  snprintf(key, sizeof key, "%s thread's name after", name);
  REC(key, "kr=%d type=%#x", kr, type);
  kr = thread_terminate(t);
  snprintf(key, sizeof key, "terminate %s thread again", name);
  REC(key, "kr=%#x", kr);
}

int main(void) {
  run("ARM_THREAD_STATE64", ARM_THREAD_STATE64, 0);
  run("ARM_THREAD_STATE", ARM_THREAD_STATE, 1);
  thread_act_t t = MACH_PORT_NULL;
  REC("create, a word short", "kr=%d", create(ARM_THREAD_STATE64, 1, 0, &t));
  REC("create, unified a word short", "kr=%d", create(ARM_THREAD_STATE, 1, 0, &t));
  REC("create, flavor 0x63", "kr=%d", create(0x63, 0, 0, &t));
  REC("create, ARM_NEON_STATE64", "kr=%d", create(ARM_NEON_STATE64, 0, 0, &t));
  REC("terminate the task port", "kr=%#x", thread_terminate(mach_task_self()));
  ABI_END();
  return 0;
}
