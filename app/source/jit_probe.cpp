// Runs a few generated instructions in the code cache before the recompiler
// uses it. On some consoles the first write is reported to hang, and memory
// that is not executable ends the application, so the test runs in a thread
// of its own and leaves a marker file while it is running.
// Method from Salsa64 (src/platform/ps3/rec_cache.c, GPL-2.0-or-later).
#include "app.h"
#include <stdio.h>
#include <unistd.h>
#include <sys/thread.h>

#ifdef PS3_CORE
#define MARKER "/dev_hdd0/tmp/dosbox-jit-probe-running"
#else
#define MARKER DATA_DIR "/jit-probe-running"
#endif

extern "C" uint8_t dosbox_codecache[];

static volatile int stage, finished, passed;
static uintptr_t descriptor[3];

static int write_and_run(volatile uint32_t* code, int add) {
	stage = 2;
	code[0] = 0x1C630003;					// mulli r3,r3,3
	code[1] = 0x38630000 | (add & 0xFFFF);	// addi r3,r3,add
	code[2] = 0x4E800020;					// blr
	stage = 3;
	__asm__ volatile("dcbst 0,%0; sync; icbi 0,%0; sync; isync" : : "r"(code) : "memory");
	stage = 4;
	uintptr_t toc;
	__asm__ volatile("mr %0,2" : "=r"(toc));
	descriptor[0] = (uintptr_t)code;
	descriptor[1] = toc;
	descriptor[2] = 0;
	int (*volatile function)(int) = (int (*)(int))(void*)descriptor;
	__asm__ volatile("" : : "r"(descriptor) : "memory");
	return function(5);
}

static void probe_thread(void*) {
	// The end of the first page is unused by the recompiler. RPCS3 needs that: it
	// keeps the first decoded instruction of each address.
	volatile uint32_t* code = (volatile uint32_t*)(dosbox_codecache + 4096 - 128);
	stage = 1;
	uint32_t before = code[0];
	(void)before;
	// the second run fails if the old instructions are still cached
	passed = write_and_run(code, 7) == 22 && write_and_run(code, 9) == 24;
	__asm__ volatile("sync" : : : "memory");
	finished = 1;
	sysThreadExit(0);
}

bool jit_probe(const char** why) {
	static char reason[120];
	static const char* const stages[] = {"start", "read", "write", "cache flush", "execution"};
	*why = reason;
	if (FILE* f = fopen(MARKER, "r")) {
		fclose(f);
		snprintf(reason, sizeof(reason), "an earlier test ended the app; delete %s to retry", MARKER);
		return false;
	}
	FILE* f = fopen(MARKER, "w");
	if (f) { fputs("running\n", f); fclose(f); }
	sys_ppu_thread_t thread;
	if (sysThreadCreate(&thread, probe_thread, NULL, 1000, 0x4000, 0, (char*)"jit probe")) {
		remove(MARKER);
		snprintf(reason, sizeof(reason), "the test thread could not be started");
		return false;
	}
	for (int i = 0; i < 2000 && !finished; i++) usleep(1000);
	remove(MARKER);
	if (!finished) snprintf(reason, sizeof(reason), "code cache test stuck at: %s", stages[stage]);
	else if (!passed) snprintf(reason, sizeof(reason), "generated code gave a wrong result");
	else reason[0] = 0;
	return finished && passed;
}
