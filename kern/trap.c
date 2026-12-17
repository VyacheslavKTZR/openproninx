#include "trap.h"
#include "defs.h"
#include "memlayout.h"
#include "uvm.h"
#include "mmu.h"
#include "proc.h"
#include "sched.h"
#include "mutex.h"
#include "x86.h"
#include "inc/abi.h"

/* Interrupt descriptor table and the dispatch that runs off it. The IDT is
 * built once from the vector stubs, then every trap lands in trap(). */

struct gatedesc idt[256];
extern uintptr_t vectors[];
volatile uint64_t ticks;

void tvinit(void) {
  int i;

  for (i = 0; i < 256; i++)
    SETGATE(idt[i], 0, SEG_KCODE << 3, vectors[i], 0);
  SETGATE(idt[T_SYSCALL], 0, SEG_KCODE << 3, vectors[T_SYSCALL], DPL_USER);
  SETGATE(idt[T_BRKPT], 0, SEG_KCODE << 3, vectors[T_BRKPT], DPL_USER);

  /* These four may fire with a corrupted kernel stack, so they run on
   * their own emergency stacks. */
  idt[T_DBLFLT].ist = IST_DBLFLT;
  idt[T_NMI].ist = IST_NMI;
  idt[T_MCHK].ist = IST_MCHK;
  idt[T_DEBUG].ist = IST_DEBUG;
}

static uint strays;

#define NMI_PARITY (1 << 7)
#define NMI_IOCHAN (1 << 6)

static int panic_on_nmi = 0xff;

void trap_sysctl(void) {
  int v;

  if (getenv_int("machdep.panic_on_nmi", &v))
    panic_on_nmi = v;
  sysctl_add_int("machdep.panic_on_nmi", &panic_on_nmi,
                 FNU_CTLF_STDIO | FNU_CTLF_WRITE, 0, 0xff);
}

static void nmi_call_kdb(void) {
  int status = inb(0x61), seen = 0;

  printf("NMI ISA %x\n", status);
  if (status & NMI_PARITY) {
    printf("RAM parity error, likely hardware failure.\n");
    seen = 1;
  }
  if (status & NMI_IOCHAN) {
    printf("I/O channel check, likely hardware failure.\n");
    seen = 1;
  }
  if (seen && (panic_on_nmi & 1) != 0)
    panic("NMI indicates hardware failure");
  if (!seen && panic_on_nmi != 0)
    panic("NMI");
}

/* Serialise NMIs: the first one reports, the rest park their cpu. */
static volatile int nmi_kdb_lock;

static void nmi_intr(void) {
  if (__sync_bool_compare_and_swap(&nmi_kdb_lock, 0, 1)) {
    nmi_call_kdb();
  } else {
    curcpu()->halted = 1;
    while (!__sync_bool_compare_and_swap(&nmi_kdb_lock, 0, 1))
      __asm __volatile("pause");
    curcpu()->halted = 0;
  }
  __sync_lock_release(&nmi_kdb_lock);
}

void idtinit(void) {
  lidt(idt, sizeof(idt));
  mcheck_init();
}

void trap(struct trapframe *frame) {
  uintptr_t fault_va =
      frame->trapno == T_PGFLT ? rcr2() : 0; /* before anything faults */
  int signo, reason, perr = FNU_ERR_FAULT;

  if (curproc != 0 && (frame->cs & 3) == DPL_USER)
    curproc->tf = frame;

  if (frame->trapno == T_SYSCALL) {
    struct proc *self = curproc;

    sti();
    if (self->killed) {
      exit();
    }
    /* FNU_PT_SYSCALL */
    if (self->p_p->traced && self->p_p->pt_syscall) {
      self->p_p->pt_report = FNU_PTRACE_SCE;
      self->p_p->pt_other = 0;
      sig_post(self, FNU_SIG_BREAK, 0);
      sig_deliver(frame);
      if (self->killed)
        exit();
      if (self->p_p->pt_emu)
        self->p_p->pt_emu = 0;
      else
        syscall();
      if (self->p_p->traced && self->p_p->pt_syscall) {
        self->p_p->pt_report = FNU_PTRACE_SCX;
        sig_post(self, FNU_SIG_BREAK, 0);
      }
    } else {
      syscall();
    }
    if (curproc->killed) {
      exit();
    }
    sched_userret(self);
    if (sched_wanted())
      yield(0);
    sig_deliver(frame);
    return;
  }

  /* A hardware breakpoint tripped. */
  if (frame->trapno == T_DEBUG && curproc != 0 &&
      (frame->cs & 3) == DPL_USER) {
    uint64_t dr6 = dbregs_status();
    if (curproc->p_p->traced && (dr6 & 0xf) != 0) {
      curproc->dbregs[6] = dr6;
      curproc->p_p->pt_report = FNU_PTRACE_HWBP;
      curproc->p_p->pt_other = 0;
    }
  }

  /* A page fault may sleep on the disk, so take interrupts as they were. */
  if (frame->trapno == T_PGFLT && curproc != 0 && fault_va < USERTOP &&
      ((frame->cs & 3) == DPL_USER || curcpu()->spinlock_count == 0) &&
      (frame->err & (PGFLT_PRESENT | PGFLT_FETCH)) !=
          (PGFLT_PRESENT | PGFLT_FETCH)) {
    if (frame->rflags & FL_IF)
      sti();
    if ((perr = vm_fault(curproc, fault_va, (frame->err & PGFLT_WRITE) != 0)) ==
        0)
      return;
  }
  if (frame->trapno == T_PGFLT && (frame->cs & 3) == 0 && curproc != 0 &&
      curproc->pcb_onfault != 0) {
    frame->rip = curproc->pcb_onfault;
    curproc->pcb_onfault = 0;
    return;
  }

  switch (frame->trapno) {
  case T_APIC_TIMER:
    hardclock((frame->cs & 3) == DPL_USER);
    lapiceoi();
    break;

  case T_IPI_SIGNOTIFY:
    lapiceoi();
    break;

  case T_IPI_TLB:
    tlb_flush_ack();
    lapiceoi();
    break;

  case T_IPI_HALT:
    /* going down */
    lapiceoi();
    cli();
    system_halt_handoff();
    curcpu()->halted = 1;
    for (;;)
      hlt();

  case T_NMI:
    if (!lockup_nmi(frame))
      nmi_intr();
    break;

  case T_MCHK:
    printf("cpu%d: machine check at rip 0x%lx\n", cpuid(), frame->rip);
    if (mcheck_report("now") == 0)
      printf("MCE: no bank holds a record\n");
    panic("machine check");

  case T_DBLFLT:
    printf("cpu%d: double fault rip 0x%lx rsp 0x%lx cr2 0x%lx\n", cpuid(),
            frame->rip, frame->rsp, rcr2());
    if (curproc != 0 && rcr2() < (uintptr_t)curproc->kstack &&
        rcr2() >= (uintptr_t)curproc->kstack - PGSIZE)
      panic("kernel stack overflow, pid %d", curproc->p_p->pid);
    panic("double fault");

  default:
    if (intr_is_device_vector((int)frame->trapno)) {
      if (intr_dispatch((int)frame->trapno) == 0 && ++strays <= 8)
        printf("cpu%d: nobody claims vector %d\n", cpuid(),
                (int)frame->trapno);
      lapiceoi();
      break;
    }
    if (frame->trapno == T_APIC_SPURIOUS)
      break;
    if (frame->trapno == T_APIC_ERROR) {
      lapic_error();
      lapiceoi();
      break;
    }
    if (frame->trapno >= T_IRQ0 && frame->trapno < T_IRQ0 + 16 &&
        pic_spurious((int)(frame->trapno - T_IRQ0)))
      break;
    if (frame->trapno == 15 || frame->trapno >= 20) {
      if (++strays <= 8)
        printf("cpu%d: stray interrupt, vector %d\n", cpuid(),
                (int)frame->trapno);
      if (frame->trapno >= T_IRQ0)
        lapiceoi();
      break;
    }
    if ((frame->cs & 3) == 0 && frame->trapno == T_GPFLT) {
      uintptr_t handler;

      spinlock_enter();
      if ((handler = curcpu()->onfault) != 0)
        curcpu()->onfault = 0;
      spinlock_exit();
      if (handler != 0) {
        frame->rip = handler;
        break;
      }
    }
    if (curproc == NULL || (frame->cs & 3) == 0) {
      printf("unexpected trap %lu err 0x%lx from cpu %d rip 0x%lx rsp 0x%lx "
              "(cr2=0x%lx)\n",
              frame->trapno, frame->err, cpuid(), frame->rip, frame->rsp,
              fault_va);
      if (frame->rip == 0)
        printf("  called from 0x%lx\n", *(uint64_t *)frame->rsp);
      panic("trap");
    }
    signo = sig_for_trap(curproc, frame, fault_va, perr, &reason);
    trapsignal(curproc, signo, reason,
               frame->trapno == T_PGFLT ? fault_va : frame->rip);
  }

  if (curproc && curproc->killed && (frame->cs & 3) == DPL_USER) {
    exit();
  }

  /* never inside a spin lock */
  if (curproc != 0 && (frame->cs & 3) == DPL_USER)
    sched_userret(curproc);
  if (curproc && curproc->state == RUNNING && sched_wanted() &&
      ((frame->cs & 3) == DPL_USER || (frame->rflags & FL_IF)))
    yield(0);

  if (curproc && curproc->killed && (frame->cs & 3) == DPL_USER) {
    exit();
  }

  sig_deliver(frame);
}
