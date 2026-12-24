/* Coroutine switch for big-endian 64-bit PowerPC (PS3 and ppc64 Linux), with
   the libco interface. libco's own ppc.c keeps its switch code in a data
   array, and the PS3 does not execute data. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <libco.h>

typedef struct
{
   uint64_t r1, lr, r2, cr;
   uint64_t gpr[18];             /* r14-r31 */
   uint64_t fpr[18];             /* f14-f31 */
   uint8_t  vr[12 * 16 + 16];    /* v20-v31, plus room for alignment */
   void (*entry)(void);
   void *memory;
} context_t;

/* void co_swap(context_t *to (r3), context_t *from (r4)) */
__asm__(
   "  .pushsection .text\n"
   "  .balign 16\n"
   "  .globl co_swap_code\n"
   "co_swap_code:\n"
   "  mflr 0\n"
   "  mfcr 5\n"
   "  std 1,0(4)\n  std 0,8(4)\n  std 2,16(4)\n  std 5,24(4)\n"
   "  .irp r,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
   "  std \\r,(32+8*(\\r-14))(4)\n"
   "  stfd \\r,(176+8*(\\r-14))(4)\n"
   "  .endr\n"
#ifdef __ALTIVEC__
   "  addi 6,4,335\n  rldicr 6,6,0,59\n"
   "  .irp r,20,21,22,23,24,25,26,27,28,29,30,31\n"
   "  li 7,16*(\\r-20)\n  stvx \\r,6,7\n"
   "  .endr\n"
   "  addi 6,3,335\n  rldicr 6,6,0,59\n"
   "  .irp r,20,21,22,23,24,25,26,27,28,29,30,31\n"
   "  li 7,16*(\\r-20)\n  lvx \\r,6,7\n"
   "  .endr\n"
#endif
   "  .irp r,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
   "  ld \\r,(32+8*(\\r-14))(3)\n"
   "  lfd \\r,(176+8*(\\r-14))(3)\n"
   "  .endr\n"
   "  ld 1,0(3)\n  ld 0,8(3)\n  ld 2,16(3)\n  ld 5,24(3)\n"
   "  mtlr 0\n"
   "  mtcrf 255,5\n"
   "  blr\n"
   "  .popsection\n");
extern const char co_swap_code[];

static context_t main_context;
static context_t *active;

static void swap_contexts(context_t *to, context_t *from)
{
   /* a function pointer is the address of a descriptor {code, toc, env} */
   uintptr_t desc[3];
   uintptr_t toc;
   void (*volatile swap)(context_t*, context_t*);
   __asm__ volatile("mr %0,2" : "=r"(toc));
   desc[0] = (uintptr_t)co_swap_code;
   desc[1] = toc;
   desc[2] = 0;
   __asm__ volatile("" : : "r"(desc) : "memory");
   swap = (void (*)(context_t*, context_t*))(void*)desc;
   swap(to, from);
}

static void co_entrypoint(void)
{
   for (;;)
      active->entry();
}

cothread_t co_active(void)
{
   if (!active)
      active = &main_context;
   return active;
}

cothread_t co_create(unsigned int size, void (*entry)(void))
{
   uintptr_t toc, top;
   context_t *c = (context_t*)calloc(1, sizeof(context_t));
   co_active();
   if (!c)
      return 0;
   size = (size + 1023) & ~1023u;
   c->memory = malloc(size);
   if (!c->memory)
   {
      free(c);
      return 0;
   }
   __asm__ volatile("mr %0,2" : "=r"(toc));
   top = (((uintptr_t)c->memory + size) & ~(uintptr_t)15) - 256;
   memset((void*)top, 0, 256);
   c->r1    = top;
   c->lr    = *(const uintptr_t*)(uintptr_t)co_entrypoint;
   c->r2    = toc;
   c->entry = entry;
   return c;
}

void co_delete(cothread_t t)
{
   context_t *c = (context_t*)t;
   if (!c || c == &main_context)
      return;
   free(c->memory);
   free(c);
}

void co_switch(cothread_t t)
{
   context_t *from = (context_t*)co_active();
   active = (context_t*)t;
   swap_contexts(active, from);
}
