// Time measuring for the PS3 build (dosbox.cpp): how long the CPU core, drawing
// and sound take. Used by the automatic cycle control and the test log.
#ifndef DOSBOX_PS3_TIME_H
#define DOSBOX_PS3_TIME_H

#if defined(__PPU__)
#define PS3_TICKS_PER_MS 79800		// time base of the PS3

static inline unsigned long long ps3_time(void) {
	unsigned long long t;
	__asm__ volatile("mftb %0" : "=r"(t));
	return t;
}

// time base ticks since the start
extern unsigned long long ps3_time_cpu, ps3_time_draw, ps3_time_mix;

// adds the time until the end of the scope to a counter
struct Ps3Timer {
	unsigned long long& sum;
	const unsigned long long start;
	Ps3Timer(unsigned long long& sum) : sum(sum), start(ps3_time()) {}
	~Ps3Timer() { sum += ps3_time() - start; }
};
#define PS3_TIMER_NAME2(line) ps3_timer_##line
#define PS3_TIMER_NAME(line) PS3_TIMER_NAME2(line)
#define PS3_TIMER(sum) Ps3Timer PS3_TIMER_NAME(__LINE__)(sum)
#else
#define PS3_TIMER(sum)
#endif

#endif
