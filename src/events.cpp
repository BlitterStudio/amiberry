/*
* UAE - The Un*x Amiga Emulator
*
* Event stuff
*
* Copyright 1995-2002 Bernd Schmidt
* Copyright 1995 Alessandro Bissacco
* Copyright 2000-2012 Toni Wilen
*/

#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "uae.h"
#include "events.h"
#ifdef WITH_PPC
#include "uae/ppc.h"
#endif
#include "xwin.h"
#include "audio.h"
#include "custom.h"
#include "cpu_thread.h"

extern uae_u8 agnus_hpos;
int custom_fastmode;
extern int linear_hpos;
void custom_trigger_start_fast(void);

evt_t event_cycles, nextevent, currcycle;
int pissoff_value = 15000 * CYCLE_UNIT;
int pissoff_nojit_value = 160 * CYCLE_UNIT;
evt_t currcycle_cck;
int is_syncline;
int syncline_cnt;
frame_time_t is_syncline_end;
int cycles_to_next_event;
int max_cycles_to_next_event;
int cycles_to_hsync_event;
evt_t start_cycles;
bool event_wait;

frame_time_t vsyncmintime, vsyncmintimepre;
frame_time_t vsyncmaxtime, vsyncwaittime;
frame_time_t vsynctimebase, cputimebase;

static void events_fast(void)
{
	cycles_do_special();
}

void events_reset_syncline(void)
{
	is_syncline = 0;
	syncline_cnt = 0;
	events_fast();
}

void events_schedule(void)
{
	evt_t mintime = EVT_MAX;
	for (int i = 0; i < ev_max; i++) {
		if (eventtab[i].active) {
			evt_t eventtime = eventtab[i].evtime - currcycle;
			if (eventtime < mintime)
				mintime = eventtime;
		}
	}
	if (mintime < EVT_MAX) {
		nextevent = currcycle + mintime;
	} else {
		nextevent = EVT_MAX;
	}
}

extern int vsync_activeheight;

static void refill_event_budget()
{
	if (!cpu_threaded_run)
		pissoff = currprefs.cachesize ? pissoff_value : pissoff_nojit_value;
}

static bool event_check_vsync(void)
{
	/* Keep only CPU emulation running while waiting for sync point. */
	if (is_syncline == -1) {

		if (!isvsync_chipset()) {
			events_reset_syncline();
			return false;
		}
		// wait for vblank
		audio_finish_pull();
		int done = vsync_isdone(NULL);
		if (done == -2) {
			// if no vsync thread
			int vp = target_get_display_scanline(-1);
			if (vp < is_syncline_end)
				done = 1;
			else if (vp > is_syncline_end)
				is_syncline_end = vp;
		}
		if (!done) {
#ifdef WITH_PPC
			if (ppc_state) {
				uae_ppc_execute_quick();
			}
#endif
			refill_event_budget();
			return true;
		}
		vsync_clear();
		vsync_event_done();

	} else if (is_syncline == -2) {

		if (!isvsync_chipset()) {
			events_reset_syncline();
			return false;
		}
		// wait for vblank or early vblank
		audio_finish_pull();
		int done = vsync_isdone(NULL);
		if (done == -2)
			done = 0;
		int vp = target_get_display_scanline(-1);
		if (vp < 0 || vp >= is_syncline_end)
			done = 1;
		if (!done) {
#ifdef WITH_PPC
			if (ppc_state) {
				uae_ppc_execute_quick();
			}
#endif
			refill_event_budget();
			return true;
		}
		vsync_clear();
		vsync_event_done();

	} else if (is_syncline == -3) {
		if (!isvsync_chipset()) {
			events_reset_syncline();
			return false;
		}
		// not vblank
		audio_finish_pull();
		int vp = target_get_display_scanline(-1);
		if (vp <= 0) {
#ifdef WITH_PPC
			if (ppc_state) {
				uae_ppc_execute_quick();
			}
#endif
			refill_event_budget();
			return true;
		}
		vsync_clear();
		vsync_event_done();

	} else if (is_syncline > 0) {

		if (!isvsync_chipset()) {
			events_reset_syncline();
			return false;
		}
		audio_finish_pull();
		// wait for specific scanline
		int vp = target_get_display_scanline(-1);
		if (vp < 0 || is_syncline > vp) {
#ifdef WITH_PPC
			if (ppc_state) {
				uae_ppc_execute_check();
			}
#endif
			refill_event_budget();
			return true;
		}
		vsync_event_done();

	}
	else if (is_syncline <= -100) {

		if (!isvsync_chipset()) {
			events_reset_syncline();
			return false;
		}
		audio_finish_pull();
		// wait for specific scanline
		int vp = target_get_display_scanline(-1);
		if (vp < 0 || vp >= (-(is_syncline + 100))) {
#ifdef WITH_PPC
			if (ppc_state) {
				uae_ppc_execute_check();
			}
#endif
			refill_event_budget();
			return true;
		}
		vsync_event_done();

	} else if (is_syncline == -10) {

		// wait is_syncline_end
		if (event_wait) {
			frame_time_t rpt = read_processor_time();
			frame_time_t v = rpt - is_syncline_end;
			if (v < 0) {
#ifdef WITH_PPC
				if (ppc_state) {
					uae_ppc_execute_check();
				}
#endif
				refill_event_budget();
				return true;
			}
		}
		events_reset_syncline();

	} else if (is_syncline < -10) {

		// wait is_syncline_end/vsyncmintime
		if (event_wait) {
			frame_time_t rpt = read_processor_time();
			frame_time_t v = rpt - vsyncmintime;
			frame_time_t v2 = rpt - is_syncline_end;
			if (v > vsynctimebase || v < -vsynctimebase) {
				v = 0;
			}
			if (v < 0 && v2 < 0) {
#ifdef WITH_PPC
				if (ppc_state) {
					if (is_syncline == -11) {
						uae_ppc_execute_check();
					} else {
						uae_ppc_execute_quick();
					}
				}
#endif
				refill_event_budget();

				return true;
			}
		}
		events_reset_syncline();
	}
	return false;
}

// The CPU can normally use this time with the chipset stopped. Wait out
// the host deadline instead of ending it early and speeding up emulation.
void events_wait_extra_cpu_time(void)
{
	while (is_syncline <= -10 && is_syncline > -100 && !quit_program) {
		event_check_vsync();
	}
}

void do_cycles_normal(int cycles_to_add)
{
	while ((nextevent - currcycle) <= cycles_to_add) {

		cycles_to_add -= (int)(nextevent - currcycle);
		currcycle = nextevent;

		for (int i = 0; i < ev_max; i++) {
			if (eventtab[i].active && eventtab[i].evtime == currcycle) {
				if (eventtab[i].handler == NULL) {
					gui_message(_T("eventtab[%d].handler is null!\n"), i);
					eventtab[i].active = 0;
				} else {
					(*eventtab[i].handler)();
				}
			}
		}
		events_schedule();

	}
	currcycle += cycles_to_add;
}

static int cycles_to_add_remain;

void do_cycles_slow(int cycles_to_add)
{
	if (cpu_threaded_run) {
		if (cpu_thread_is_worker()) {
			cpu_thread_worker_cycles(cycles_to_add);
			return;
		}
		if (!is_mainthread())
			return;
	}

#ifdef WITH_X86
#if 0
	if (x86_turbo_on) {
		execute_other_cpu_single();
	}
#endif
#endif

	if (is_syncline) {
		if (syncline_cnt > 0) {
			syncline_cnt--;
			return;
		}
		// runs CPU emulation with chipset stopped
		// when there is free time to do so.
		if (event_check_vsync()) {
			syncline_cnt = currprefs.cachesize ? 2 : 256;
			return;
		}
	}

	cycles_to_add += cycles_to_add_remain;
	cycles_to_add_remain = 0;

	if (!cpu_threaded_run) {
		if ((pissoff -= cycles_to_add) >= 0) {
			return;
		}
		cycles_to_add = -pissoff;
		pissoff = 0;
	}

	while (cycles_to_add >= CYCLE_UNIT) {

		if (!eventtab[ev_sync].active) {
			int cyc = cycles_to_add;
			cyc = do_cycles_cck(cyc);
			cycles_to_add -= cyc;
		} else {
			do_cycles_normal(cycles_to_add);
			cycles_to_add = 0;
		}

	}

	int remain = cycles_to_add;
	cycles_to_add_remain += remain;
}

static int event2max;
static int firstvent2idx;
static uae_u64 event2seq;

// A reused slot may precede older writes to the same interrupt register.
static bool event2_before(int a, int b)
{
	const ev2 &lhs = eventtab2[a], &rhs = eventtab2[b];
	return lhs.evtime < rhs.evtime || (lhs.evtime == rhs.evtime && lhs.sequence < rhs.sequence);
}

static void events_schedule_misc(void)
{
	firstvent2idx = -1;
	for (int i = 0; i < event2max; i++) {
		if (eventtab2[i].active && (firstvent2idx < 0 || event2_before(i, firstvent2idx)))
			firstvent2idx = i;
	}
	ev &misc = eventtab[ev_misc];
	misc.active = firstvent2idx >= 0;
	if (misc.active) {
		misc.oldcycles = get_cycles();
		misc.evtime = eventtab2[firstvent2idx].evtime;
	}
}

static void event2_dispatch(int slot)
{
	ev2 &e = eventtab2[slot];
	e.active = false;
	e.handler(e.data);
}

void MISC_handler(void)
{
	if (firstvent2idx < 0 || !eventtab2[firstvent2idx].active)
		events_schedule_misc();
	while (firstvent2idx >= 0 && eventtab2[firstvent2idx].evtime == get_cycles()) {
		const int slot = firstvent2idx;
		firstvent2idx = -1;
		eventtab[ev_misc].active = false;
		event2_dispatch(slot);
		// The callback may have cancelled another event or reused this slot.
		events_schedule_misc();
	}
}

// Save the dispatch order, not the slot numbers. The sequence limit excludes
// events queued by callbacks while processing this batch.
int event2_pending(int *slots, uae_u64 &through)
{
	through = event2seq;
	int count = 0;
	for (int i = 0; i < event2max; i++) {
		if (!eventtab2[i].active)
			continue;
		int j = count++;
		while (j > 0 && event2_before(i, slots[j - 1])) {
			slots[j] = slots[j - 1];
			j--;
		}
		slots[j] = i;
	}
	return count;
}

void event2_drain(void)
{
	int slots[ev2_max];
	uae_u64 through;
	const int count = event2_pending(slots, through);
	for (int i = 0; i < count; i++) {
		const ev2 &e = eventtab2[slots[i]];
		if (e.active && e.sequence <= through)
			event2_dispatch(slots[i]);
	}
	events_schedule_misc();
	events_schedule();
}

void event2_newevent_xx_ce(evt_t t, uae_u32 data, evfunc2 func)
{
	if (!currprefs.cpu_memory_cycle_exact) {
		func(data);
		return;
	}
	event2_newevent_xx(-1, t, data, func);
}

static void event2_enqueue(int no, evt_t t, uae_u32 data, evfunc2 func, bool restoring)
{
	const evt_t et = get_cycles() + t;
	const uae_u64 through = event2seq;
	while (no < 0) {
		int last = -1;
		for (int i = 0; i < event2max; i++) {
			const ev2 &e = eventtab2[i];
			if (!e.active) {
				if (no < 0)
					no = i;
			} else if (e.evtime == et && (last < 0 || e.sequence > eventtab2[last].sequence)) {
				last = i;
			}
		}
		// Never fold a SET across a CLEAR, even when both SETs are identical.
		if (!restoring && last >= 0 && eventtab2[last].handler == func) {
			if (eventtab2[last].data == data)
				return;
			if (no < 0 && event2max == ev2_max && func == event_doint_delay_do_ext) {
				eventtab2[last].data |= data;
				return;
			}
		}
		if (no >= 0)
			break;
		if (event2max < ev2_max) {
			no = event2max;
			event2max *= 2;
			break;
		}
		// Only force each originally pending event once. A periodic timer
		// can refill its slot with the same deadline without time advancing.
		int earliest = -1;
		for (int i = 0; i < event2max; i++) {
			if (eventtab2[i].sequence <= through && (earliest < 0 || event2_before(i, earliest)))
				earliest = i;
		}
		if (earliest < 0) {
			write_log(_T("event2 queue full of recurring events, dropping new event\n"));
			return;
		}
		event2_dispatch(earliest);
	}
	ev2 *e = &eventtab2[no];
	e->sequence = ++event2seq;
	e->active = true;
	e->evtime = et;
	e->handler = func;
	e->data = data;
	events_schedule_misc();
	events_schedule();
}

void event2_newevent_xx(int no, evt_t t, uae_u32 data, evfunc2 func)
{
	event2_enqueue(no, t, data, func, false);
}

void event2_restore(evt_t t, uae_u32 data, evfunc2 func)
{
	// Two identical records may have had a cancelled event between them.
	event2_enqueue(-1, t, data, func, true);
}

void event2_newevent_x_replace_exists(evt_t t, uae_u32 data, evfunc2 func)
{
	for (int i = 0; i < event2max; i++) {
		if (eventtab2[i].active && eventtab2[i].handler == func) {
			eventtab2[i].active = false;
			if (t <= 0) {
				func(data);
				return;
			}
			event2_newevent_xx(-1, t * CYCLE_UNIT, data, func);
			return;
		}
	}
}

void event2_newevent_x_remove(evfunc2 func)
{
	for (int i = 0; i < event2max; i++) {
		if (eventtab2[i].active && eventtab2[i].handler == func) {
			eventtab2[i].active = false;
		}
	}
}

bool event2_newevent_x_exists(evfunc2 func)
{
	for (int i = 0; i < event2max; i++) {
		if (eventtab2[i].active && eventtab2[i].handler == func) {
			return true;
		}
	}
	return false;
}

void event2_newevent_x_replace(evt_t t, uae_u32 data, evfunc2 func)
{
	event2_newevent_x_remove(func);
	if (t <= 0) {
		func(data);
		return;
	}
	event2_newevent_xx(-1, t * CYCLE_UNIT, data, func);
}

void event2_newevent_x_add_not_exists(evt_t t, uae_u32 data, evfunc2 func)
{
	if (event2_newevent_x_exists(func)) {
		return;
	}
	if (t <= 0) {
		func(data);
		return;
	}
	event2_newevent_xx(-1, t * CYCLE_UNIT, data, func);
}

void event_init(void)
{
}

void clear_events(void)
{
	nextevent = EVT_MAX;
	for (int i = 0; i < ev_max; i++) {
		eventtab[i].active = 0;
		eventtab[i].oldcycles = get_cycles();
	}
	event2max = 2;
	event2seq = 0;
	for (int i = 0; i < ev2_max; i++) {
		eventtab2[i].active = 0;
	}
	firstvent2idx = -1;
}
