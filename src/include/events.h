 /*
  * UAE - The Un*x Amiga Emulator
  *
  * Events
  * These are best for low-frequency events. Having too many of them,
  * or using them for events that occur too frequently, can cause massive
  * slowdown.
  *
  * Copyright 1995-1998 Bernd Schmidt
  */

#ifndef UAE_EVENTS_H
#define UAE_EVENTS_H

#include "uae/types.h"

#undef EVENT_DEBUG

#include "machdep/rpt.h"

#define EVT_MAX 0x7fffffffffffffff

extern frame_time_t vsyncmintime, vsyncmintimepre;
extern frame_time_t vsyncmaxtime, vsyncwaittime;
extern frame_time_t vsynctimebase, cputimebase, syncbase;
extern void reset_frame_rate_hack(void);
extern evt_t vsync_cycles;
extern evt_t start_cycles;
extern bool event_wait;
extern int slow_cpu_access;

extern void event_init(void);
extern void compute_vsynctime(void);
extern void init_eventtab(void);
extern void do_cycles_ce(int cycles);
extern void do_cycles_ce020(int cycles);
extern int ce020_cycle_remainder;
extern void events_schedule(void);
extern void do_cycles_slow(int cycles_to_add);
extern void do_cycles_normal(int cycles_to_add);
extern void events_reset_syncline(void);
extern void events_wait_extra_cpu_time(void);
extern void clear_events(void);

extern bool is_cycle_ce(uaecptr);

extern evt_t currcycle, nextevent;
extern evt_t currcycle_cck;
extern int is_syncline;
extern evt_t is_syncline_end;
typedef void (*evfunc)(void);
typedef void (*evfunc2)(uae_u32);

struct ev
{
	bool active;
	evt_t evtime, oldcycles;
	evfunc handler;
};

struct ev2
{
	bool active;
	evt_t evtime;
	uae_u32 data;
	evfunc2 handler;
	uae_u64 sequence;
};

// hsync handlers must have priority over misc
enum {
	ev_sync,
	ev_cia,
	ev_misc,
	ev_audio,
	ev_max
};

enum {
	ev2_misc,
	ev2_max = 16
};

extern int pissoff_value;
extern int pissoff_nojit_value;
extern int pissoff;

// The CPU runs on a thread of its own. Decided by m68k_run() from the
// cpu_threaded option and the CPU emulation in use; only changed while no CPU
// loop runs.
extern bool cpu_threaded_run;

bool cpu_thread_is_worker();
void cpu_thread_kick();
void cpu_thread_worker_cycles(int cycles);
// Register values for the CPU thread's snapshot (newcpu.cpp), main thread only.
bool custom_cpu_thread_pos(uae_u16 *vposr, uae_u16 *vhposr);
void custom_cpu_thread_regs(uae_u16 *dmaconr_intenar_intreqr_adkconr);
bool cia_cpu_thread_pra(uae_u8 *v);

extern int do_cycles_cck(int);

#define countdown pissoff
extern int syncline_cnt;

// do_cycles_slow()'s most frequent case inline: while the CPU runs with the
// chipset stopped (syncline), most instructions only count down syncline_cnt.
STATIC_INLINE void do_cycles(int cycles_to_add)
{
	if (is_syncline && syncline_cnt > 0 && !cpu_threaded_run) {
		syncline_cnt--;
		return;
	}
	do_cycles_slow(cycles_to_add);
}

extern struct ev eventtab[ev_max];
extern struct ev2 eventtab2[ev2_max];

extern int maxhpos;
extern int custom_fastmode;

STATIC_INLINE void cycles_do_special (void)
{
	// Threaded: the countdown also accounts executed cycles, so compiled code
	// is made to leave without losing them (see cpu_thread_kick()).
	if (cpu_threaded_run) {
#ifdef JIT
		if (currprefs.cachesize)
			cpu_thread_kick();
#endif
		return;
	}
#ifdef JIT
	if (currprefs.cachesize) {
		if (pissoff >= 0)
			pissoff = -1;
	} else
#endif
	{
		pissoff = 0;
	}
}

STATIC_INLINE void do_extra_cycles(int cycles_to_add)
{
	if (cpu_threaded_run && !cpu_thread_is_worker())
		return;
	pissoff -= cycles_to_add;
}

STATIC_INLINE evt_t get_cycles(void)
{
	return currcycle;
}
STATIC_INLINE evt_t get_cck_cycles(void)
{
	return currcycle_cck;
}
STATIC_INLINE uae_s32 get_cck_cycles_sub(evt_t cck1, evt_t cck2)
{
	assert(cck1 - cck2 < 0x10000000);
	assert(cck1 - cck2 > -0x10000000);
	return (uae_s32)(cck1 - cck2);
}
STATIC_INLINE uae_s32 get_cck_cycles_diff(evt_t cck)
{
	return get_cck_cycles_sub(get_cck_cycles(), cck);
}
STATIC_INLINE void set_cycles (evt_t x)
{
	currcycle = x;
#ifdef EVT_DEBUG
	if (currcycle & (CYCLE_UNIT - 1))
		write_log (_T("%x\n"), currcycle);
#endif
}

STATIC_INLINE uae_u8 current_hpos_safe(void)
{
	extern uae_u8 agnus_hpos;
	return agnus_hpos;
}
STATIC_INLINE uae_u8 current_hpos(void)
{
	uae_u8 hp = current_hpos_safe();
	return hp;
}

extern uae_u8 current_hpos(void);

STATIC_INLINE bool cycles_in_range(evt_t endcycles)
{
	evt_t c = get_cycles();
	return endcycles > c;
}

extern void MISC_handler(void);
extern int event2_pending(int *slots, uae_u64 &through);
extern void event2_drain(void);
extern void event2_restore(evt_t t, uae_u32 data, evfunc2 func);
extern void event2_newevent_xx(int no, evt_t t, uae_u32 data, evfunc2 func);
extern void event2_newevent_x_replace(evt_t t, uae_u32 data, evfunc2 func);
extern void event2_newevent_x_replace_exists(evt_t t, uae_u32 data, evfunc2 func);
extern void event2_newevent_x_add_not_exists(evt_t t, uae_u32 data, evfunc2 func);
extern void event2_newevent_x_remove(evfunc2 func);
extern void event2_newevent_xx_ce(evt_t t, uae_u32 data, evfunc2 func);
bool event2_newevent_x_exists(evfunc2 func);

STATIC_INLINE void event2_newevent_x(int no, evt_t t, uae_u32 data, evfunc2 func)
{
	if (t <= 0) {
		func(data);
		return;
	}
	event2_newevent_xx(no, t * CYCLE_UNIT, data, func);
}

STATIC_INLINE void event2_newevent(int no, evt_t t, uae_u32 data)
{
	event2_newevent_x(no, t, data, eventtab2[no].handler);
}
STATIC_INLINE void event2_newevent2(evt_t t, uae_u32 data, evfunc2 func)
{
	event2_newevent_x(-1, t, data, func);
}

STATIC_INLINE void event2_remevent(int no)
{
	eventtab2[no].active = 0;
}

void event_audxdat_func(uae_u32);
void event_setdsr(uae_u32);
void event_CIA_synced_interrupt(uae_u32);
void event_CIA_tod_inc_event(uae_u32);
void event_DISK_handler(uae_u32 data);

#endif /* UAE_EVENTS_H */
