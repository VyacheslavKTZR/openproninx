/* FNU/OpenProninx -- x86-64 port I/O and privileged-instruction helpers.
 *
 * Every routine below is a `static inline` wrapper for a single machine
 * instruction, so the compiler folds it straight into the caller. This is
 * the only door the kernel has to ports, descriptor tables, control and
 * debug registers, model-specific registers and the interrupt flag.
 */
#ifndef PRONINX_X86_64_X86_H
#define PRONINX_X86_64_X86_H

#include "inc/types.h"

/* ------------------------------------------------------------------ */
/* Port I/O.  The port number is always carried in %dx; the width comes
 * from the accumulator register (%al, %ax or %eax) on the other side. */

static inline uchar inb(ushort port) {
  uchar v;

  __asm __volatile("inb %1,%0" : "=a"(v) : "d"(port));
  return v;
}

static inline ushort inw(ushort port) {
  ushort v;

  __asm __volatile("inw %1,%0" : "=a"(v) : "d"(port));
  return v;
}

static inline uint inl(ushort port) {
  uint v;

  __asm __volatile("inl %1,%0" : "=a"(v) : "d"(port));
  return v;
}

static inline void outb(ushort port, uchar v) {
  __asm __volatile("outb %0,%1" : : "a"(v), "d"(port));
}

static inline void outw(ushort port, ushort v) {
  __asm __volatile("outw %0,%1" : : "a"(v), "d"(port));
}

static inline void outl(ushort port, uint v) {
  __asm __volatile("outl %0,%1" : : "a"(v), "d"(port));
}

/* Block transfers: %dx is the port, %es:%edi / %ds:%esi the buffer and
 * %ecx the number of 32-bit words. `cld` pins the direction flag forward
 * so the pointer walks up regardless of what ran before. */
static inline void insl(int port, void *addr, int cnt) {
  __asm __volatile("cld; rep insl"
                   : "=D"(addr), "=c"(cnt)
                   : "d"(port), "0"(addr), "1"(cnt)
                   : "memory", "cc");
}

static inline void outsl(int port, const void *addr, int cnt) {
  __asm __volatile("cld; rep outsl"
                   : "=S"(addr), "=c"(cnt)
                   : "d"(port), "0"(addr), "1"(cnt)
                   : "cc");
}

/* ------------------------------------------------------------------ */
/* Descriptor-table registers.  GDTR/IDTR take a 10-byte record in the
 * form {uint16 limit; uint64 base}, which is easiest to lay down as five
 * 16-bit halves on the stack. */

struct segdesc;
struct gatedesc;

static inline void lgdt(struct segdesc *p, uint16_t size) {
  volatile uint16_t raw[5];
  uintptr_t base = (uintptr_t)p;

  raw[0] = size - 1;
  raw[1] = base & 0xffff;
  raw[2] = (base >> 16) & 0xffff;
  raw[3] = (base >> 32) & 0xffff;
  raw[4] = (base >> 48) & 0xffff;

  __asm __volatile("lgdt (%0)" : : "r"(raw));
}

static inline void lidt(struct gatedesc *p, uint16_t size) {
  volatile uint16_t raw[5];
  uintptr_t base = (uintptr_t)p;

  raw[0] = size - 1;
  raw[1] = base & 0xffff;
  raw[2] = (base >> 16) & 0xffff;
  raw[3] = (base >> 32) & 0xffff;
  raw[4] = (base >> 48) & 0xffff;

  __asm __volatile("lidt (%0)" : : "r"(raw));
}

static inline void ltr(uint16_t sel) {
  __asm __volatile("ltr %0" : : "r"(sel));
}

/* ------------------------------------------------------------------ */
/* Interrupt flag, control/debug registers and the cache flush. */

static inline void cli(void) { __asm __volatile("cli"); }

static inline void sti(void) { __asm __volatile("sti"); }

static inline void lcr3(uintptr_t val) {
  __asm __volatile("movq %0,%%cr3" : : "r"(val) : "memory");
}

static inline uintptr_t rcr3(void) {
  uintptr_t v;

  __asm __volatile("movq %%cr3,%0" : "=r"(v));
  return v;
}

static inline uintptr_t rcr0(void) {
  uintptr_t v;

  __asm __volatile("mov %%cr0,%0" : "=r"(v));
  return v;
}

static inline void lcr0(uintptr_t v) {
  __asm __volatile("mov %0,%%cr0" : : "r"(v));
}

static inline void wbinvd(void) { __asm __volatile("wbinvd" ::: "memory"); }

static inline uintptr_t rcr2(void) {
  uintptr_t v;

  __asm __volatile("movq %%cr2,%0" : "=r"(v));
  return v;
}

static inline uintptr_t rcr4(void) {
  uintptr_t v;

  __asm __volatile("movq %%cr4,%0" : "=r"(v));
  return v;
}

static inline void lcr4(uintptr_t val) {
  __asm __volatile("movq %0,%%cr4" : : "r"(val));
}

/* ------------------------------------------------------------------ */
/* Atomics and memory ordering. */

#define mb() __asm __volatile("mfence" : : : "memory")

static inline uint atomic_fetchadd_int(volatile uint *p, uint v) {
  __asm __volatile("lock; xaddl %0,%1" : "+r"(v), "+m"(*p) : : "cc");
  return v;
}

static inline ulong atomic_fetchadd_long(volatile ulong *p, ulong v) {
  __asm __volatile("lock; xaddq %0,%1" : "+r"(v), "+m"(*p) : : "cc");
  return v;
}

static inline uint xchg(volatile uint *addr, uint newval) {
  uint old;

  __asm __volatile("lock; xchgl %0, %1"
                   : "+m"(*addr), "=a"(old)
                   : "1"(newval)
                   : "cc");
  return old;
}

static inline uint readeflags(void) {
  ulong f;

  __asm __volatile("pushfq; pop %0" : "=r"(f));
  return (uint)f;
}

/* ------------------------------------------------------------------ */
/* Model-specific registers, the timestamp counter and CPUID. */

#define MSR_FS_BASE 0xC0000100
#define MSR_GS_BASE 0xC0000101
#define MSR_KERNEL_GS_BASE 0xC0000102

static inline void wrmsr(uint32_t msr, uint64_t val) {
  uint32_t lo = (uint32_t)val;
  uint32_t hi = (uint32_t)(val >> 32);

  __asm __volatile("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

static inline uint64_t rdmsr(uint32_t msr) {
  uint32_t lo, hi;

  __asm __volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
  return ((uint64_t)hi << 32) | lo;
}

static inline uint64_t rdtsc(void) {
  uint32_t lo, hi;

  __asm __volatile("rdtsc" : "=a"(lo), "=d"(hi));
  return ((uint64_t)hi << 32) | lo;
}

static inline void cpuid_count(uint32_t leaf, uint32_t sub, uint32_t *a,
                               uint32_t *b, uint32_t *c, uint32_t *d) {
  __asm __volatile("cpuid"
                   : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                   : "a"(leaf), "c"(sub));
}

static inline void hlt(void) { __asm __volatile("hlt"); }

/* ------------------------------------------------------------------ */
/* The frame traps push on the stack, laid out exactly as the hardware
 * writes it and as trap entry/exit code expects to read it. */

struct trapframe {
  uint64_t rax;
  uint64_t rbx;
  uint64_t rcx;
  uint64_t rdx;
  uint64_t rbp;
  uint64_t rsi;
  uint64_t rdi;
  uint64_t r8;
  uint64_t r9;
  uint64_t r10;
  uint64_t r11;
  uint64_t r12;
  uint64_t r13;
  uint64_t r14;
  uint64_t r15;

  uint64_t trapno;

  uint64_t err;
  uint64_t rip;
  uint16_t cs;
  uint16_t padding_cs1;
  uint32_t padding_cs2;
  uint64_t rflags;

  /* Present only on a ring change, i.e. a trap taken from user mode. */
  uint64_t rsp;
  uint16_t ss;
  uint16_t padding_ss1;
  uint32_t padding_ss2;
};

typedef struct trapframe trapframe_t __aligned(16);

#endif /* PRONINX_X86_64_X86_H */
