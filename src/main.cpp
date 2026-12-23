/*
* UAE - The Un*x Amiga Emulator
*
* Main program
*
* Copyright 1995 Ed Hanway
* Copyright 1995, 1996, 1997 Bernd Schmidt
*/
#include <algorithm>
#include <iostream>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <filesystem>

#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "uae.h"
#include "gensound.h"
#include "audio.h"
#include "events.h"
#include "memory.h"
#include "custom.h"
#ifdef SERIAL_PORT
#include "serial.h"
#endif
#include "newcpu.h"
#include "disk.h"
#include "debug.h"
#include "xwin.h"
#include "inputdevice.h"
#include "keybuf.h"
#include "gui.h"
#include "zfile.h"
#include "rommgr.h"
#include "autoconf.h"
#include "native2amiga.h"
#include "savestate.h"
#include "blkdev.h"
#ifndef LIBRETRO
#include "osdep/settings/settings_definitions.h"
#endif
#include "consolehook.h"
#include "gfxboard.h"
#ifdef WITH_LUA
#include "luascript.h"
#endif
#include "cpuboard.h"
#ifdef WITH_PPC
#include "uae/ppc.h"
#endif
#include "devices.h"
#ifdef JIT
#include "jit/compemu.h"
#endif
#include "disasm.h"
#include "uae/vm.h"
#ifdef RETROPLATFORM
#include "rp.h"
#endif

#include <iostream>
#if defined(__linux__)
#include <linux/kd.h>
#endif
#ifndef _WIN32
#include <sys/ioctl.h>
#endif

#include "fsdb.h"
#ifndef LIBRETRO
#include "amiberry_update.h"
#endif
#include "amiberry_rp9.h"


// Special version string so that AmigaOS can detect it
static const char __ver[] = "$VER: Amiberry v" AMIBERRY_VERSION " (" AMIBERRY_BUILD_DATE ")";

long int version = 256 * 65536L * UAEMAJOR + 65536L * UAEMINOR + UAESUBREV;

extern int console_logging;
struct uae_prefs currprefs, changed_prefs;
int config_changed, config_changed_flags;

bool no_gui = false, quit_to_gui = false;
bool cloanto_rom = false;
bool kickstart_rom = true;
bool console_emulation = 0;
TCHAR console_path[MAX_DPATH] = { 0 };

struct gui_info gui_data;

static TCHAR optionsfile[MAX_DPATH];

static uae_u32 randseed;

static uae_u32 xorshiftstate;
static uae_u32 xorshift32()
{
	uae_u32 x = xorshiftstate;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	xorshiftstate = x;
	return xorshiftstate;
}

uae_u32 uaerand()
{
	if (xorshiftstate == 0) {
		xorshiftstate = randseed;
		if (!xorshiftstate) {
			randseed = 1;
			xorshiftstate = 1;
		}
	}
	uae_u32 r = xorshift32();
	return r;
}

uae_u32 uaerandgetseed()
{
	if (!randseed) {
		randseed = 1;
		xorshiftstate = 1;
	}
	return randseed;
}

void uaerandomizeseed(void)
{
	if (currprefs.seed == 0) {
		uae_u32 t = getlocaltime();
		uaesetrandseed(t);
	} else {
		uaesetrandseed(currprefs.seed);
	}
}

uae_u32 uaesetrandseed(uae_u32 seed)
{
	if (!seed) {
		seed = 1;
	}
	randseed = seed;
	xorshiftstate = seed;
	return randseed;
}

void my_trim(TCHAR *s)
{
	while (uaetcslen(s) > 0 && _tcscspn(s, _T("\t \r\n")) == 0)
		memmove (s, s + 1, (uaetcslen(s + 1) + 1) * sizeof (TCHAR));
	int len = uaetcslen(s);
	while (len > 0 && _tcscspn(s + len - 1, _T("\t \r\n")) == 0)
		s[--len] = '\0';
}

TCHAR *my_strdup_trim (const TCHAR *s)
{
	if (s[0] == 0)
		return my_strdup(s);
	while (_tcscspn(s, _T("\t \r\n")) == 0)
		s++;
	int len = uaetcslen(s);
	while (len > 0 && _tcscspn(s + len - 1, _T("\t \r\n")) == 0)
		len--;
	auto* out = xmalloc(TCHAR, len + 1);
	memcpy(out, s, len * sizeof (TCHAR));
	out[len] = 0;
	return out;
}

static void fixup_prefs_dim2(int monid, struct wh *wh)
{
	if (wh->special)
		return;
	if (wh->width < 160) {
		if (!monid)
			error_log (_T("Width (%d) must be at least 160."), wh->width);
		wh->width = 160;
	}
	if (wh->height < 128) {
		if (!monid)
			error_log (_T("Height (%d) must be at least 128."), wh->height);
		wh->height = 128;
	}

	wh->width += 3;
	wh->width &= ~3;

	if (wh->width > max_uae_width) {
		if (!monid)
			error_log (_T("Width (%d) max is %d."), wh->width, max_uae_width);
		wh->width = max_uae_width;
	}
	if (wh->height > max_uae_height) {
		if (!monid)
			error_log (_T("Height (%d) max is %d."), wh->height, max_uae_height);
		wh->height = max_uae_height;
	}
}

void fixup_prefs_dimensions (struct uae_prefs *prefs)
{
	for (int i = 0; i < MAX_AMIGADISPLAYS; i++) {
		fixup_prefs_dim2(i, &prefs->gfx_monitor[i].gfx_size_fs);
		fixup_prefs_dim2(i, &prefs->gfx_monitor[i].gfx_size_win);
	}
	if (prefs->gfx_apmode[1].gfx_vsync > 0)
		prefs->gfx_apmode[1].gfx_vsyncmode = 1;

	for (int i = 0; i < 2; i++) {
		struct apmode *ap = &prefs->gfx_apmode[i];
		ap->gfx_backbuffers = std::max(ap->gfx_backbuffers, 1);
		ap->gfx_vflip = 0;
		ap->gfx_strobo = false;
		if (ap->gfx_vsync) {
			if (ap->gfx_vsyncmode) {
				if (ap->gfx_fullscreen != 0) {
					ap->gfx_backbuffers = 1;
					ap->gfx_strobo = prefs->lightboost_strobo;
				} else {
					ap->gfx_vsyncmode = 0;
					ap->gfx_vsync = 0;
				}
			} else {
				// legacy vsync: always wait for flip
				ap->gfx_vflip = -1;
				if (ap->gfx_vflip)
					ap->gfx_strobo = prefs->lightboost_strobo;
			}
		} else {
			if (ap->gfx_backbuffers > 0 && (prefs->gfx_api > 1 || prefs->gfx_variable_sync))
				ap->gfx_strobo = prefs->lightboost_strobo;
			// no vsync: wait if triple bufferirng
			if (ap->gfx_backbuffers >= 2)
				ap->gfx_vflip = -1;
		}
		if (prefs->gf[i].gfx_filter == 0) {
			prefs->gf[i].gfx_filter = 1;
		}
		if (i == 0) {
			if (prefs->gf[i].gfx_filter == 0 && prefs->monitoremu) {
				error_log(_T("Display port adapter emulation require at least null filter enabled."));
				prefs->gf[i].gfx_filter = 1;
			}
			if (prefs->gf[i].gfx_filter == 0 && prefs->cs_cd32fmv) {
				error_log(_T("CD32 MPEG module overlay support require at least null filter enabled."));
				prefs->gf[i].gfx_filter = 1;
			}
			if (prefs->gf[i].gfx_filter == 0 && (prefs->genlock && prefs->genlock_image)) {
				error_log(_T("Genlock emulation require at least null filter enabled."));
				prefs->gf[i].gfx_filter = 1;
			}
		}
	}
}

void fixup_cpu (struct uae_prefs *p)
{
	if (p->cpu_frequency == 1000000)
		p->cpu_frequency = 0;

	if (p->cpu_model >= 68020 && p->cpuboard_type && p->address_space_24 && cpuboard_32bit(p)) {
		error_log (_T("24-bit address space is not supported with selected accelerator board configuration."));
		p->address_space_24 = false;
	}
	if (p->cpu_model >= 68040 && p->address_space_24) {
		error_log (_T("24-bit address space is not supported with 68040/060 configurations."));
		p->address_space_24 = false;
	}
	if (p->cpu_model < 68020 && p->fpu_model && (p->cpu_compatible || p->cpu_memory_cycle_exact)) {
		error_log (_T("FPU is not supported with 68000/010 configurations."));
		p->fpu_model = 0;
	}

	switch (p->cpu_model)
	{
	case 68000:
		break;
	case 68010:
		break;
	case 68020:
		break;
	case 68030:
		break;
	case 68040:
		if (p->fpu_model)
			p->fpu_model = 68040;
		break;
	case 68060:
		if (p->fpu_model)
			p->fpu_model = 68060;
		break;
	}

#ifndef WITH_PPC
	if (cpuboard_is_ppc_accelerator(p)) {
		p->cpuboard_type = 0;
		p->cpuboard_subtype = 0;
		p->cpuboard_settings = 0;
	}
	p->ppc_mode = 0;
	p->ppc_model[0] = 0;
	// PPC_IMPLEMENTATION_AUTO is only visible when WITH_PPC includes uae/ppc.h.
	p->ppc_implementation = 0;
	p->ppc_cpu_idle = 0;
#endif

#ifdef WITH_PPC
	// 1 = "automatic" PPC config
	if (p->ppc_mode == 1) {
		cpuboard_setboard(p,  BOARD_CYBERSTORM, BOARD_CYBERSTORM_SUB_PPC);
		if (p->cs_compatible == CP_A1200) {
			cpuboard_setboard(p,  BOARD_BLIZZARD, BOARD_BLIZZARD_SUB_PPC);
		} else if (p->cs_compatible != CP_A4000 && p->cs_compatible != CP_A4000T && p->cs_compatible != CP_A3000 && p->cs_compatible != CP_A3000T) {
			if ((p->cs_ide == IDE_A600A1200 || p->cs_pcmcia) && p->cs_mbdmac <= 0) {
				cpuboard_setboard(p,  BOARD_BLIZZARD, BOARD_BLIZZARD_SUB_PPC);
			}
		}
		p->cpuboardmem1.size = std::max<uae_u32>(p->cpuboardmem1.size, 8 * 1024 * 1024);
	}
	// A PPC board always runs the PPC, as on the hardware, and everything
	// that has to know about the PPC tests ppc_mode: a missing or empty
	// ppc_model becomes manual.
	if (!p->ppc_mode && cpuboard_is_ppc_accelerator(p)) {
		error_log(_T("PPC CPU emulation cannot be disabled while a PPC accelerator board is selected: set to manual."));
		p->ppc_mode = 2;
	}
#endif

	if (p->cachesize_inhibit) {
		p->cachesize = 0;
	}
	if (p->cpu_model < 68020 && p->cachesize) {
		p->cachesize = 0;
		error_log (_T("JIT requires 68020 or better CPU."));
	}
#ifdef AMIBERRY
	// compfpu is the user's preference and only takes effect with JIT and an
	// FPU (avoid_fpu and the fpp.cpp JIT paths need both), so keep it while
	// either is off instead of losing it.
#else
	if ((p->fpu_model == 0 || !p->cachesize) && p->compfpu) {
		p->compfpu = false;
	}
#endif

	if (!p->cpu_memory_cycle_exact && p->cpu_cycle_exact)
		p->cpu_memory_cycle_exact = true;

	if (p->cpu_model >= 68040 && p->cachesize && p->cpu_compatible)
		p->cpu_compatible = false;

	if ((p->cpu_model < 68030 || p->cachesize) && p->mmu_model) {
		error_log (_T("MMU emulation requires 68030/040/060 and it is not JIT compatible."));
		p->mmu_model = 0;
	}

	if (p->cachesize && p->cpu_memory_cycle_exact) {
		error_log (_T("JIT and cycle-exact can't be enabled simultaneously."));
		p->cachesize = 0;
	}
	if (p->cachesize && (p->fpu_no_unimplemented || p->int_no_unimplemented)) {
		error_log (_T("JIT is not compatible with unimplemented CPU/FPU instruction emulation."));
		p->fpu_no_unimplemented = p->int_no_unimplemented = false;
	}
	// The exact FPU core works with the JIT too: the JIT then compiles FPU
	// instructions as calls into it instead of to host floating point.

#ifdef JIT
	if (p->comptrustbyte < 0 || p->comptrustbyte > 3) {
		error_log(_T("Bad value for comptrustbyte parameter: value must be within 0..2."));
		p->comptrustbyte = 1;
	}
	if (p->comptrustword < 0 || p->comptrustword > 3) {
		error_log(_T("Bad value for comptrustword parameter: value must be within 0..2."));
		p->comptrustword = 1;
	}
	if (p->comptrustlong < 0 || p->comptrustlong > 3) {
		error_log(_T("Bad value for comptrustlong parameter: value must be within 0..2."));
		p->comptrustlong = 1;
	}
	if (p->comptrustnaddr < 0 || p->comptrustnaddr > 3) {
		error_log(_T("Bad value for comptrustnaddr parameter: value must be within 0..2."));
		p->comptrustnaddr = 1;
	}
	if (p->cachesize < 0 || p->cachesize > MAX_JIT_CACHE || (p->cachesize > 0 && p->cachesize < MIN_JIT_CACHE)) {
		error_log(_T("JIT Bad value for cachesize parameter: value must zero or within %d..%d."), MIN_JIT_CACHE, MAX_JIT_CACHE);
		p->cachesize = 0;
	}
#endif


	if (p->immediate_blits && p->waiting_blits) {
		error_log (_T("Immediate blitter and waiting blits can't be enabled simultaneously.\n"));
		p->waiting_blits = 0;
	}
	if (p->cpu_memory_cycle_exact && p->cpu_model <= 68010 && p->waiting_blits) {
		error_log(_T("Wait for blitter is not available in 68000/68010 cycle exact modes.\n"));
		p->waiting_blits = 0;
	}

	if (p->blitter_cycle_exact && !p->cpu_memory_cycle_exact) {
		error_log(_T("Blitter cycle-exact requires at least CPU memory cycle-exact.\n"));
		p->blitter_cycle_exact = 0;
	}
	if (p->cpu_memory_cycle_exact)
		p->cpu_compatible = true;

	if (p->cpu_memory_cycle_exact && p->produce_sound == 0) {
		p->produce_sound = 1;
		error_log(_T("Cycle-exact mode requires at least Disabled but emulated sound setting."));
	}

	if (p->cpu_data_cache && (!p->cpu_compatible || p->cachesize || p->cpu_model < 68030)) {
		p->cpu_data_cache = false;
		error_log(_T("Data cache emulation requires More compatible, is not JIT compatible, 68030+ only."));
	}
	if (p->cpu_data_cache && (p->uaeboard != 3 && need_uae_boot_rom(p))) {
		p->cpu_data_cache = false;
		error_log(_T("Data cache emulation requires Indirect UAE Boot ROM."));
	}

	// pre-4.4.0 didn't support cpu multiplier in prefetch mode without cycle-exact
	// set pre-4.4.0 defaults first
	if (!p->cpu_cycle_exact && p->cpu_compatible && !p->cpu_clock_multiplier && p->config_version) {
		if (p->cpu_model < 68020) {
			p->cpu_clock_multiplier = 2 * 256;
		} else if (p->cpu_model == 68020) {
			p->cpu_clock_multiplier = 4 * 256;
		} else {
			p->cpu_clock_multiplier = 8 * 256;
		}
	}

}

void fixup_prefs (struct uae_prefs *p, bool userconfig)
{
#ifdef AMIBERRY
	p->gfx_apmode[APMODE_NATIVE].gfx_fullscreen = amiberry_normalize_gfx_fullscreen_mode(
		p->gfx_apmode[APMODE_NATIVE].gfx_fullscreen);
	p->gfx_apmode[APMODE_RTG].gfx_fullscreen = amiberry_normalize_gfx_fullscreen_mode(
		p->gfx_apmode[APMODE_RTG].gfx_fullscreen);
#endif

	const int saved_cs_ide = p->cs_ide;
	const int saved_cs_mbdmac = p->cs_mbdmac;
	built_in_chipset_prefs(p);
	if (saved_cs_ide != p->cs_ide)
		p->cs_ide = saved_cs_ide;
	if (saved_cs_mbdmac != p->cs_mbdmac)
		p->cs_mbdmac = saved_cs_mbdmac;

	fixup_cpu (p);
	cfgfile_compatibility_rtg(p);
#ifdef AMIBERRY
	cfgfile_compatibility_rtg_pixelformat(p);
#endif
	cfgfile_compatibility_romtype(p);

#ifdef AMIBERRY
	if (!fixup_prefs_preview_active)
#endif
	read_kickstart_version(p);

	if (p->cpuboard_type && p->cpuboardmem1.size > cpuboard_maxmemory(p)) {
		error_log(_T("Unsupported accelerator board memory size %d (0x%x).\n"), p->cpuboardmem1.size, p->cpuboardmem1.size);
		p->cpuboardmem1.size = cpuboard_maxmemory(p);
	}
	if (cpuboard_memorytype(p) == BOARD_MEMORY_HIGHMEM) {
		p->mbresmem_high.size = p->cpuboardmem1.size;
	} else if (cpuboard_memorytype(p) == BOARD_MEMORY_Z2) {
		p->fastmem[0].size = p->cpuboardmem1.size;
	} else if (cpuboard_memorytype(p) == BOARD_MEMORY_25BITMEM) {
		p->mem25bit.size = p->cpuboardmem1.size;
	} else if (cpuboard_memorytype(p) == BOARD_MEMORY_CUSTOM_32) {
		p->mem25bit.size = 0;
	}

	if (((p->chipmem.size & (p->chipmem.size - 1)) != 0 && p->chipmem.size != 0x180000)
		|| p->chipmem.size < 0x20000
		|| p->chipmem.size > 0x800000)
	{
		error_log (_T("Unsupported chipmem size %d (0x%x)."), p->chipmem.size, p->chipmem.size);
		p->chipmem.size = 0x200000;
	}

	if (p->chipmem.size == 0x180000 && p->cachesize) {
		error_log(_T("JIT unsupported chipmem size %d (0x%x)."), p->chipmem.size, p->chipmem.size);
		p->chipmem.size = 0x200000;
	}

	for (auto& i : p->fastmem) {
		if ((i.size & i.size - 1) != 0
			|| (i.size != 0 && (i.size < 0x10000 || i.size > 0x800000)))
		{
			error_log (_T("Unsupported fastmem size %d (0x%x)."), i.size, i.size);
			i.size = 0;
		}
	}

	if (p->monitoremu && p->monitoremu_mon > 0) {
		if (isfullscreen() != 0) {
			p->monitoremu_mon = 0;
			error_log(_T("Multi virtual monitor support requires windowed mode."));
		}
	}

	bool initial_monitor = false;
	for (int i = 0; i < MAX_RTG_BOARDS; i++) {
		struct rtgboardconfig *rbc = &p->rtgboards[i];
		if (rbc->initial_active) {
			if (initial_monitor) {
				rbc->initial_active = false;
				error_log(_T("Only one graphics card can be initial active."));
			}
			initial_monitor = true;
		}
		if (rbc->monitor_id > 0 && p->monitoremu_mon == rbc->monitor_id) {
			error_log(_T("Video port monitor %d was allocated for graphics card %d."), rbc->monitor_id + 1, i + 1);
			p->monitoremu_mon = 0;
		}
		if (rbc->monitor_id > 0) {
			if (!p->gfx_api) {
				rbc->monitor_id = 0;
				error_log(_T("Multi virtual monitor support requires OpenGL mode."));
			}
			if (isfullscreen() > 0) {
				rbc->monitor_id = 0;
				error_log(_T("Multi virtual monitor support is not available in fullscreen mode."));
			}
		}
		if (rbc->rtgmem_size > max_z3fastmem && rbc->rtgmem_type == GFXBOARD_UAE_Z3)
		{
			error_log(
				_T("Graphics card memory size %d (0x%x) larger than maximum reserved %zu (0x%zx)."), rbc->rtgmem_size,
				rbc->rtgmem_size, max_z3fastmem, max_z3fastmem);
			rbc->rtgmem_size = max_z3fastmem;
		}

		if ((rbc->rtgmem_size & rbc->rtgmem_size - 1) != 0 || (rbc->rtgmem_size != 0 && rbc->rtgmem_size < 0x100000))
		{
			error_log(_T("Unsupported graphics card memory size %d (0x%x)."), rbc->rtgmem_size, rbc->rtgmem_size);
			if (rbc->rtgmem_size > max_z3fastmem)
				rbc->rtgmem_size = max_z3fastmem;
			else
				rbc->rtgmem_size = 0;
		}
		for (int j = 0; j < MAX_RTG_BOARDS; j++) {
			struct rtgboardconfig *rbc2 = &p->rtgboards[j];
			if (j == i)
				continue;
			if (rbc->monitor_id > 0 && rbc2->monitor_id == rbc->monitor_id) {
				rbc2->monitor_id = 0;
				error_log(_T("Graphics card %d and %d can't use same monitor %d."), i + 1, j + 1);
			}
		}
	}

	for (auto& i : p->z3fastmem)
	{
		if ((i.size & i.size - 1) != 0 || (i.size != 0 && i.size < 0x100000))
		{
			error_log (_T("Unsupported Zorro III fastmem size %d (0x%x)."), i.size, i.size);
			i.size = 0;
		}
	}

	p->z3autoconfig_start &= ~0xffff;
	if (p->z3autoconfig_start != 0 && p->z3autoconfig_start < 0x1000000)
		p->z3autoconfig_start = 0x1000000;

	if (p->z3chipmem.size > max_z3fastmem) {
		error_log (_T("Zorro III fake chipmem size %d (0x%x) larger than max reserved %zu (0x%zx)."), p->z3chipmem.size, p->z3chipmem.size, max_z3fastmem, max_z3fastmem);
		p->z3chipmem.size = max_z3fastmem;
	}
	if (((p->z3chipmem.size & p->z3chipmem.size - 1) != 0 && p->z3chipmem.size != 0x18000000 && p->z3chipmem.size != 0x30000000) || (p->z3chipmem.size != 0 && p->z3chipmem.size < 0x100000))
	{
		error_log (_T("Unsupported 32-bit chipmem size %d (0x%x)."), p->z3chipmem.size, p->z3chipmem.size);
		p->z3chipmem.size = 0;
	}

	if (p->address_space_24 && (p->z3fastmem[0].size != 0 || p->z3fastmem[1].size != 0 || p->z3fastmem[2].size != 0 || p->z3fastmem[3].size != 0 || p->z3chipmem.size != 0)) {
		p->z3fastmem[0].size = p->z3fastmem[1].size = p->z3fastmem[2].size = p->z3fastmem[3].size = 0;
		p->z3chipmem.size = 0;
		error_log (_T("Can't use a Z3 graphics card or 32-bit memory when using a 24 bit address space."));
	}

	if (p->bogomem.size != 0 && p->bogomem.size != 0x80000 && p->bogomem.size != 0x100000 && p->bogomem.size != 0x180000 && p->bogomem.size != 0x1c0000) {
		error_log (_T("Unsupported bogomem size %d (0x%x)"), p->bogomem.size, p->bogomem.size);
		p->bogomem.size = 0;
	}

	if (p->bogomem.size > 0x180000 && (p->cs_fatgaryrev >= 0 || p->cs_ide || p->cs_ramseyrev >= 0)) {
		p->bogomem.size = 0x180000;
		error_log(_T("Possible Gayle bogomem conflict fixed."));
	}
	if (p->chipmem.size > 0x200000 && (p->fastmem[0].size > 262144 || p->fastmem[1].size > 262144)) {
		error_log(_T("You can't use fastmem and more than 2MB chip at the same time."));
		p->chipmem.size = 0x200000;
	}
	if (p->bogomem.size == 0x180000 && p->cachesize) {
		error_log(_T("JIT unsupported bogomem size %d (0x%x)."), p->bogomem.size, p->bogomem.size);
		p->bogomem.size = 0x100000;
	}
	if (p->mem25bit.size > 128 * 1024 * 1024 || (p->mem25bit.size & 0xfffff)) {
		p->mem25bit.size = 0;
		error_log(_T("Unsupported 25bit RAM size"));
	}
	if (p->mbresmem_low.size > 0x04000000 || (p->mbresmem_low.size & 0xfffff)) {
		p->mbresmem_low.size = 0;
		error_log (_T("Unsupported Mainboard RAM size"));
	}
	if (p->mbresmem_high.size > 0x08000000 || (p->mbresmem_high.size & 0xfffff)) {
		p->mbresmem_high.size = 0;
		error_log (_T("Unsupported CPU Board RAM size."));
	}

	for (auto& rtgboard : p->rtgboards)
	{
		auto* const rbc = &rtgboard;
		if (p->chipmem.size > 0x200000 && rbc->rtgmem_size && gfxboard_get_configtype(rbc) == 2) {
			error_log(_T("You can't use Zorro II RTG and more than 2MB chip at the same time."));
			p->chipmem.size = 0x200000;
		}
		if (rbc->rtgmem_type >= GFXBOARD_HARDWARE) {
			if (gfxboard_get_vram_min(rbc) > 0 && rbc->rtgmem_size < gfxboard_get_vram_min (rbc)) {
				error_log(_T("Graphics card memory size %d (0x%x) smaller than minimum hardware supported %d (0x%x)."),
					rbc->rtgmem_size, rbc->rtgmem_size, gfxboard_get_vram_min(rbc), gfxboard_get_vram_min(rbc));
				rbc->rtgmem_size = gfxboard_get_vram_min (rbc);
			}
			if (p->address_space_24 && gfxboard_get_configtype(rbc) == 3) {
				rbc->rtgmem_type = GFXBOARD_UAE_Z2;
				rbc->rtgmem_size = 0;
				error_log (_T("Z3 RTG and 24-bit address space are not compatible."));
			}
			if (gfxboard_get_vram_max(rbc) > 0 && rbc->rtgmem_size > gfxboard_get_vram_max(rbc)) {
				error_log(_T("Graphics card memory size %d (0x%x) larger than maximum hardware supported %d (0x%x)."),
					rbc->rtgmem_size, rbc->rtgmem_size, gfxboard_get_vram_max(rbc), gfxboard_get_vram_max(rbc));
				rbc->rtgmem_size = gfxboard_get_vram_max(rbc);
			}
		}
		if (p->address_space_24 && rbc->rtgmem_size && rbc->rtgmem_type == GFXBOARD_UAE_Z3) {
			error_log (_T("Z3 RTG and 24bit address space are not compatible."));
			rbc->rtgmem_type = GFXBOARD_UAE_Z2;
			rbc->rtgmem_size = 0;
		}
	}

	if (p->cs_z3autoconfig && p->address_space_24) {
		p->cs_z3autoconfig = false;
		error_log (_T("Z3 autoconfig and 24bit address space are not compatible."));
	}

	if (p->produce_sound < 0 || p->produce_sound > 3) {
		error_log (_T("Bad value for -S parameter: enable value must be within 0..3."));
		p->produce_sound = 0;
	}

	for (auto& rtgboard : p->rtgboards)
	{
		if (rtgboard.rtgmem_size > 0 && rtgboard.rtgmem_type == GFXBOARD_UAE_Z3 && p->address_space_24) {
			error_log (_T("UAEGFX Z3 RTG can't be used if address space is 24-bit."));
			rtgboard.rtgmem_size = 0;
		}
	}

#if !defined (BSDSOCKET)
	if (p->socket_emu) {
		write_log (_T("Compile-time option of BSDSOCKET_SUPPORTED was not enabled.  You can't use bsd-socket emulation.\n"));
		p->socket_emu = 0;
		err = 1;
	}
#endif
	if (p->socket_emu && p->uaeboard >= 3) {
		write_log(_T("bsdsocket.library is not compatible with indirect UAE Boot ROM.\n"));
		p->socket_emu = false;
	}

	if (p->nr_floppies < 0 || p->nr_floppies > 4) {
		error_log (_T("Invalid number of floppies.  Using 2."));
		p->nr_floppies = 2;
		p->floppyslots[0].dfxtype = 0;
		p->floppyslots[1].dfxtype = 0;
		p->floppyslots[2].dfxtype = -1;
		p->floppyslots[3].dfxtype = -1;
	}
	if (p->floppy_speed > 0 && p->floppy_speed < 10) {
		error_log (_T("Invalid floppy speed."));
		p->floppy_speed = 100;
	}
	if (p->input_mouse_speed < 1 || p->input_mouse_speed > 1000) {
		error_log (_T("Invalid mouse speed."));
		p->input_mouse_speed = 100;
	}
	if (p->collision_level < 0 || p->collision_level > 3) {
		error_log (_T("Invalid collision support level.  Using 1."));
		p->collision_level = 1;
	}
	if (p->parallel_postscript_emulation)
		p->parallel_postscript_detection = 1;
	if (p->cs_compatible == CP_GENERIC) {
		p->cs_fatgaryrev = p->cs_ramseyrev = p->cs_mbdmac = -1;
		p->cs_ide = 0;
		if (p->cpu_model >= 68020) {
			p->cs_fatgaryrev = 0;
			p->cs_ide = -1;
			p->cs_ramseyrev = 0x0f;
			p->cs_mbdmac = 0;
		}
	} else if (p->cs_compatible == 0) {
		if (p->cs_ide == IDE_A4000) {
			p->cs_fatgaryrev = std::max(p->cs_fatgaryrev, 0);
			if (p->cs_ramseyrev < 0)
				p->cs_ramseyrev = 0x0f;
		}
	}
	if (p->chipmem.size >= 0x100000)
		p->cs_1mchipjumper = true;

	/* Can't fit genlock and A2024 or Graffiti at the same time,
	 * also Graffiti uses genlock audio bit as an enable signal
	 */
	if (p->genlock && p->monitoremu) {
		error_log (_T("Genlock and A2024 or Graffiti can't be active simultaneously."));
		p->genlock = false;
	}
	if (p->cs_hacks) {
		error_log (_T("chipset_hacks is nonzero (0x%04x)."), p->cs_hacks);
	}

	fixup_prefs_dimensions (p);

#if !defined (JIT)
	p->cachesize = 0;
#endif
#ifdef CPU_68000_ONLY
	p->cpu_model = 68000;
	p->fpu_model = 0;
#endif
#ifndef CPUEMU_0
	p->cpu_compatible = 1;
	p->address_space_24 = 1;
#endif
#if !defined (CPUEMU_11) && !defined (CPUEMU_13)
	p->cpu_compatible = 0;
	p->address_space_24 = 0;
#endif
#if !defined (CPUEMU_13)
	p->cpu_cycle_exact = p->blitter_cycle_exact = false;
#endif
#ifndef AGA
	p->chipset_mask &= ~CSMASK_AGA;
#endif
#ifndef AUTOCONFIG
	p->z3fastmem[0].size = 0;
	p->fastmem[0].size = 0;
	p->rtgboards[0].rtgmem_size = 0;
#endif
#if !defined (BSDSOCKET)
	p->socket_emu = 0;
#endif
#if !defined (SCSIEMU)
	p->scsi = 0;
#endif
#if !defined (SANA2)
	p->sana2 = false;
#endif
#if !defined (UAESERIAL)
	p->uaeserial = false;
#endif
#if defined (CPUEMU_13)
	if (p->cpu_memory_cycle_exact) {
		if (p->gfx_framerate > 1) {
			error_log (_T("Cycle-exact requires disabled frameskip."));
			p->gfx_framerate = 1;
		}
		if (p->cachesize) {
			error_log (_T("Cycle-exact and JIT can't be active simultaneously."));
			p->cachesize = 0;
		}
	}
#endif
	p->gfx_framerate = std::max(p->gfx_framerate, 1);
	if (p->gfx_display_sections < 1) {
		p->gfx_display_sections = 1;
	} else if (p->gfx_display_sections > 99) {
		p->gfx_display_sections = 99;
	}
	if (p->maprom && !p->address_space_24) {
		p->maprom = 0x0f000000;
	}
	if (((p->maprom & 0xff000000) && p->address_space_24) || (p->maprom && p->mbresmem_high.size >= 0x08000000)) {
		p->maprom = 0x00e00000;
	}
	if (p->maprom && p->cpuboard_type) {
		error_log(_T("UAE Maprom and accelerator board emulation are not compatible."));
		p->maprom = 0;
	}

	if (p->tod_hack && p->cs_ciaatod == 0) {
		p->cs_ciaatod = p->ntscmode ? 2 : 1;
	}

	// The 86Box PC side does not support max speed.
	p->x86_speed_throttle = std::max<float>(p->x86_speed_throttle, 0);

	if (p->cs_hsyncadjust < 2 * 4 * 2) {
		p->cs_hsyncadjust = 2 * 4 * 2;
	}
	if (p->cs_hsyncadjust > 20 * 4 * 2) {
		p->cs_hsyncadjust = 20 * 4 * 2;
	}
	if (p->cs_vsyncadjust < 0) {
		p->cs_vsyncadjust = 0;
	}
	if (p->cs_vsyncadjust > 20 * 2) {
		p->cs_vsyncadjust = 20 * 2;
	}

	built_in_chipset_prefs (p);
#ifdef AMIBERRY
	if (!fixup_prefs_preview_active) {
#endif
	blkdev_fix_prefs (p);
	inputdevice_fix_prefs(p, userconfig);
#ifdef AMIBERRY
	}
#endif
	target_fixup_options (p);
#ifndef AMIBERRY
	// This one caused crashes in some cases, and I don't think it's actually needed in Amiberry
	cfgfile_createconfigstore(p);
#endif
}

#ifdef AMIBERRY
thread_local bool fixup_prefs_preview_active;

namespace {
// One preview: sets fixup_prefs_preview_active and, however the preview
// ends (the settings layer catches exceptions at its C boundary), clears it
// and puts back the process globals a preview reaches. The target defaults
// a preset preview applies configure the default ports through
// inputdevice_joyport_config(), which calls set_config_changed() and
// records port memory (keyboard-layout fallbacks, recently used devices);
// a preview must neither make the running emulator process a change nor
// alter that memory.
struct preview_scope {
	const int changed = config_changed;
	const int changed_flags = config_changed_flags;
	struct inputdevice_port_memory* const port_memory = inputdevice_port_memory_save();
	preview_scope() { fixup_prefs_preview_active = true; }
	~preview_scope()
	{
		fixup_prefs_preview_active = false;
		config_changed = changed;
		config_changed_flags = changed_flags;
		inputdevice_port_memory_restore(port_memory);
	}
	preview_scope(const preview_scope&) = delete;
	preview_scope& operator=(const preview_scope&) = delete;
};
}

void fixup_prefs_preview(struct uae_prefs *p)
{
	// fixup_cpu() can recompute the boot ROM type through need_uae_boot_rom().
	const int boot_rom_type = uae_boot_rom_type;
	{
		preview_scope scope;
		fixup_prefs(p, true);
	}
	uae_boot_rom_type = boot_rom_type;
}

int built_in_prefs_preview(struct uae_prefs *p, int model, int config, int compa)
{
	preview_scope scope;
	return built_in_prefs(p, model, config, compa, 0);
}
#endif

int quit_program = 0;
static int restart_program;
static TCHAR restart_config[MAX_DPATH];
static int default_config;

static void request_reset(int kind)
{
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_reset(0);
		record_dma_reset(0);
	}
#endif
	currprefs.quitstatefile[0] = changed_prefs.quitstatefile[0] = 0;

	if (quit_program == 0) {
		consolehook_shutdown();
		quit_program = -kind;
	} else if (kind != UAE_RESET_RESTORE) {
		// A real reset still needs to happen if the restore is refused.
		// Keep the sign: the CPU may already be unwinding for that request.
		if (quit_program == -UAE_RESET_RESTORE)
			quit_program = -kind;
		else if (quit_program == UAE_RESET_RESTORE)
			quit_program = kind;
	}
}

void uae_reset (int hardreset, int keyboardreset)
{
	request_reset(hardreset ? UAE_RESET_HARD : keyboardreset ? UAE_RESET_KEYBOARD : UAE_RESET);
}

void uae_reset_for_restore()
{
	request_reset(UAE_RESET_RESTORE);
}

void uae_quit (void)
{
#ifdef DEBUGGER
	deactivate_debugger ();
#endif
	consolehook_shutdown();
	if (quit_program != -UAE_QUIT)
		quit_program = -UAE_QUIT;
	target_quit ();
}

// The configuration a restart with the pending configuration starts with.
// Kept apart until the old emulation has shut down, which it does with the
// active configuration it was built from.
static struct uae_prefs restart_pending_prefs;
static bool restart_with_pending;

void uae_restart_with_pending_prefs (void)
{
	uae_restart (&currprefs, 0, nullptr);
	copy_prefs (&changed_prefs, &restart_pending_prefs);
	restart_with_pending = true;
}

bool uae_restart_pending (void)
{
	return restart_program != 0;
}

void uae_cancel_restart (void)
{
	restart_program = 0;
	restart_with_pending = false;
}

/* 0 = normal, 1 = nogui, -1 = disable nogui, -2 = autorestart */
void uae_restart(struct uae_prefs *p, int opengui, const TCHAR *cfgfile)
{
	// A later restart decides what it starts with.
	restart_with_pending = false;
	// Set restart_program before uae_quit() so target_quit() can tell a
	// restart from a real quit and avoid blocking work that only a quit
	// needs (for example waiting for the update check's thread).
	restart_program = opengui == -2 ? 4 : (opengui > 0 ? 1 : (opengui == 0 ? 2 : 3));
	uae_quit ();
	restart_config[0] = 0;
	default_config = 0;
	if (cfgfile)
		_tcscpy (restart_config, cfgfile);
	target_restart ();
}

void print_version()
{
	std::cout << get_version_string() << "\n" << get_copyright_notice() << '\n';
	exit(0);
}

static bool has_cmdline_option(int argc, TCHAR** argv, const TCHAR* option)
{
	for (int i = 1; i < argc; i++) {
		if (_tcscmp(argv[i], option) == 0) {
			return true;
		}
	}
	return false;
}

#if defined(JIT)
static inline uae_u32 arm64_mov_w0_imm16(uae_u16 imm)
{
	return 0x52800000u | (static_cast<uae_u32>(imm) << 5);
}

#if defined(CPU_AARCH64) || defined(CPU_x86_64)
// Emit a "return imm32" stub for the host architecture. Returns the number
// of bytes written. The stub is the smallest function we can call from C++:
//   ARM64:   MOV w0, #imm16 ; RET            (8 bytes, low 16 bits used)
//   x86_64:  MOV EAX, imm32 ; RET            (6 bytes, full 32 bits used)
// EAX/W0 is the integer return register on both ABIs.
static size_t jit_selftest_emit_return_imm(uae_u8* dst, uae_u32 imm)
{
#if defined(CPU_AARCH64)
	constexpr uae_u32 arm64_ret = 0xD65F03C0u;
	auto* code = reinterpret_cast<uae_u32*>(dst);
	code[0] = arm64_mov_w0_imm16(static_cast<uae_u16>(imm));
	code[1] = arm64_ret;
	return 8;
#else // CPU_x86_64
	dst[0] = 0xB8; // MOV EAX, imm32
	dst[1] = static_cast<uae_u8>(imm & 0xff);
	dst[2] = static_cast<uae_u8>((imm >> 8) & 0xff);
	dst[3] = static_cast<uae_u8>((imm >> 16) & 0xff);
	dst[4] = static_cast<uae_u8>((imm >> 24) & 0xff);
	dst[5] = 0xC3; // RET
	return 6;
#endif
}
#endif

int run_jit_selftest_cli(void)
{
#if defined(CPU_AARCH64) || defined(CPU_x86_64)
	// Use 16-bit-friendly values so the same constants work for the ARM64
	// MOV w0, #imm16 path and the x86_64 MOV EAX, imm32 path.
	constexpr uae_u32 first_result = 0x1234u;
	constexpr uae_u32 patched_result = 0x4B1Du;
	const int page_size = uae_vm_page_size();
	if (page_size <= 0) {
		write_log("JIT selftest: invalid VM page size (%d)\n", page_size);
		return 2;
	}

	int vm_flags = UAE_VM_JIT;

	auto* page = static_cast<uae_u8*>(
		uae_vm_alloc(static_cast<uae_u32>(page_size), vm_flags, UAE_VM_READ_WRITE_EXECUTE));
	if (!page) {
		write_log("JIT selftest: failed to allocate JIT page (flags=%d)\n", vm_flags);
		return 3;
	}

	using jit_fn_t = uae_u32 (*)();
	auto* fn = reinterpret_cast<jit_fn_t>(page);

	uae_vm_jit_write_protect(false);
	const size_t code_size = jit_selftest_emit_return_imm(page, first_result);
	__builtin___clear_cache(reinterpret_cast<char*>(page), reinterpret_cast<char*>(page + code_size));
	uae_vm_jit_write_protect(true);

	const uae_u32 first_value = fn();
	if (first_value != first_result) {
		write_log("JIT selftest: first execution mismatch, got %u expected %u\n", first_value, first_result);
		uae_vm_free(page, page_size);
		return 4;
	}

	uae_vm_jit_write_protect(false);
	const size_t patched_size = jit_selftest_emit_return_imm(page, patched_result);
	__builtin___clear_cache(reinterpret_cast<char*>(page), reinterpret_cast<char*>(page + patched_size));
	uae_vm_jit_write_protect(true);

	const uae_u32 patched_value = fn();
	if (patched_value != patched_result) {
		write_log("JIT selftest: patched execution mismatch, got %u expected %u\n", patched_value, patched_result);
		uae_vm_free(page, page_size);
		return 5;
	}

	if (!uae_vm_free(page, page_size)) {
		write_log("JIT selftest: failed to free JIT page\n");
		return 6;
	}

	write_log("JIT selftest: PASS (first=%u patched=%u)\n", first_value, patched_value);
	return 0;
#else
	write_log("JIT selftest: unsupported on this architecture\n");
	return 1;
#endif
}
#else
int run_jit_selftest_cli(void)
{
	write_log("JIT selftest: unavailable because this build was compiled without JIT\n");
	return 1;
}
#endif

void usage()
{
	std::cout << __ver << '\n';
	std::cout << "Usage:" << '\n';
	std::cout << " -h                         Show this help." << '\n';
	std::cout << " --help                     \n" << '\n';
	std::cout << " --version                  Print the version and exit." << '\n';
	std::cout << " --log                      Show log output to console." << '\n';
	std::cout << " --perf-log                 Log frame timing statistics (the Performance log setting)." << '\n';
	std::cout << " --rescan-roms              Rescan the ROM folder at startup." << '\n';
	std::cout << " --jit-selftest             Run JIT VM/write/execute selftest (ARM64 or x86_64) and exit." << '\n';
	std::cout << " --dump-paths               Resolve startup paths, print them, and exit." << '\n';
	std::cout << " --dump-config              Print the resolved configuration (defaults, config file and" << '\n';
	std::cout << "                            command line options, after fixup_prefs) and exit." << '\n';
	std::cout << " --settings-schema[=<file>] Print the shared settings layer's options (only the IDs" << '\n';
	std::cout << "                            listed in <file>), presets, resolution, availability and" << '\n';
	std::cout << "                            transition tables as JSON and exit." << '\n';
#ifdef AMIBERRY_NATIVE_UI_TESTS
	std::cout << " --native-ui-tests=<bundle> Run the native UI bridge tests (an XCTest bundle) where" << '\n';
	std::cout << "                            the GUI would open, and exit with their result." << '\n';
#endif
	std::cout << " --download-whdboot         Download/update the WHDBooter files and exit. WHDLoad" << '\n';
	std::cout << "                            comes from whdload.de; the RTB files, JST and the" << '\n';
	std::cout << "                            optional Amiga libraries from Aminet." << '\n';
	std::cout << " -f <file>                  Load a configuration file." << '\n';
	std::cout << " --config <file>            " << '\n';
	std::cout << " --apply-preset <preset>[:<config>[:<compatibility>]]" << '\n';
	std::cout << "                            Apply a Quickstart preset (for example a1200:1:1) through" << '\n';
	std::cout << "                            the shared settings layer. Combine with --dump-config." << '\n';
	std::cout << " --model <Amiga Model>      Amiga model to emulate, from the QuickStart options." << '\n';
	std::cout << "                            Available options are: A1000, A500, A500P, A600, A2000, A3000, A1200, A4000, CD32 and CDTV.\n" <<
		'\n';
	std::cout << " --autoload <file>          Load an RP9 package, a WHDLoad game (.lha, .lzh, .lzx), or a CD image." << '\n';
	std::cout << " --cdimage <file>           Load the CD image provided when starting emulation." << '\n';
	std::cout << " --statefile <file>         Load a save state file." << '\n';
	std::cout << " -s <option>=<value>        Set one or more configuration options directly, without loading a file." <<
		'\n';
	std::cout << "                            Edit a configuration file in order to know valid parameters and settings." <<
		'\n';
	std::cout << " -cfgparam <option>=<value> Set a configuration option again after each configuration file loads." << '\n';
	std::cout << " --cli [<directory>]        Console mode: boot an A1200 setup with <directory> (default: the current" << '\n';
	std::cout << "                            directory) as DH0: and use the terminal as the Amiga console." << '\n';
	std::cout << "\nAdditional options:" << '\n';
	std::cout << "amiberry <file>             Auto-detect the type of file and use the default action for it." << '\n';
	std::cout << "                            Supported file types are: .uae configs, .rp9 packages, .lha WHDLoad games, CD and disk images." << '\n';
	std::cout << " -0 <disk.adf>              Insert specified ADF image into emulated floppy drive 0-3." << '\n';
	std::cout << " -1 <disk.adf>              " << '\n';
	std::cout << " -2 <disk.adf>              " << '\n';
	std::cout << " -3 <disk.adf>              \n" << '\n';
	std::cout << " -diskswapper=d1.adf,d2.adf Comma-separated list of disk images to pre-load to the Disk Swapper." << '\n';
	std::cout << "                            Use quotes for paths with commas: \"path with,comma/d1.adf\",d2.adf" << '\n';
	std::cout << " -r <kick.rom>              Load main ROM from the specified path." << '\n';
	std::cout << " -K <kick.rom>              Load extended ROM from the specified path." << '\n';
	std::cout << " -m VOLNAME:mount_point     Attach a volume directly to the specified mount point." << '\n';
	std::cout << " -M VOLNAME:mount_point     Attach a read-only volume." << '\n';
	std::cout << " -W DEVNAME:hardfile        Attach a hardfile with the specified device name." << '\n';
	std::cout << " -p <printer>               Set the printer name for the parallel port." << '\n';
	std::cout << " -d <S|P>                   Open the serial (S) or parallel (P) port only when the Amiga uses it." << '\n';
	std::cout << " -D                         Start the built-in debugger." << '\n';
	std::cout << " -S <value>                 Sound parameter specification." << '\n';
	std::cout << " -R <value>                 Frame skip (gfx_framerate): draw one of every <value> frames." << '\n';
	std::cout << " -i                         Log illegal memory accesses (log_illegal_mem)." << '\n';
	std::cout << " -J <xy>                    Specify joystick 0 (x) and 1 (y). Possible values: 0/1 for joystick, M for mouse, and a/b/c/d." <<
		'\n';
	std::cout << " -w <value>                 CPU emulation speed. Possible values: 0 (real), -1 (fastest possible)." << '\n';
	std::cout << " -G                         Don't show the GUI, start emulation directly." << '\n';
	std::cout << " -n <value>                 Enable Immediate Blits when <value> contains 'i'." << '\n';
	std::cout << " -v <value>                 Set Chipset. Possible values: 0 (A1000 without EHB), 1 (A1000), 2 (OCS)," << '\n';
	std::cout << "                            3 (ECS Agnus), 4 (ECS Denise), 5 (Full ECS), 6 (AGA)." << '\n';
	std::cout << " -C <value>                 Set CPU specs." << '\n';
	std::cout << " -Z <value>                 Z3 FastRAM size, value in 1MB blocks, i.e. 2=2MB." << '\n';
	std::cout << " -U <value>                 RTG Memory size, value in 1MB blocks, i.e. 2=2MB." << '\n';
	std::cout << " -F <value>                 Fastmem size, value in 1MB blocks, i.e. 2=2MB." << '\n';
	std::cout << " -b <value>                 Bogomem size, value in 256KB blocks, i.e. 2=512KB." << '\n';
	std::cout << " -c <value>                 Size of chip memory (in number of 512 KBytes chunks)." << '\n';
	std::cout << " -l <value>                 Set keyboard layout language. Possible values: de, dk, us, se, fr, it, es." <<
		'\n';
	std::cout << " -O <value>                 Set graphics specs." << '\n';
	std::cout << " -o <amiberry cnf>=<value>  Set Amiberry configuration parameter with value." << '\n';
	std::cout << "                            See: https://github.com/BlitterStudio/amiberry/wiki/Amiberry.conf-options" <<
		'\n';
	std::cout << "\nExample 1:" << '\n';
	std::cout << "amiberry --model A1200 -G" << '\n';
	std::cout << "This will use the A1200 default settings as found in the QuickStart panel." << '\n';
	std::cout << "Additionally, it will override 'use_gui' to 'no', so that it enters emulation directly." << '\n';
	std::cout << "\nExample 2:" << '\n';
	std::cout << "amiberry --config conf/A500.uae --statefile savestates/game.uss -s use_gui=no" << '\n';
	std::cout << "This will load the conf/A500.uae configuration file, with the save state named game." << '\n';
	std::cout << "It will override 'use_gui' to 'no', so that it enters emulation directly." << '\n';
	std::cout << "\nExample 3:" << '\n';
	std::cout << "amiberry lha/MyGame.lha" << '\n';
	std::cout << "This will load the WHDLoad game MyGame.lha, using the autoload mechanism." << '\n';
	exit(0);
}

// Set by parse_cmdline()/parse_cmdline_2() when the recorded configuration
// source failed to load, or a required option argument was absent; the dump
// refuses to serialize in those cases instead of presenting defaults as if
// they were the requested configuration.
static bool cmdline_config_source_failed;
static bool cmdline_missing_operand;

static void parse_cmdline_2 (int argc, TCHAR **argv)
{
	cfgfile_addcfgparam (nullptr);
	for (auto i = 1; i < argc; i++) {
		if (_tcsncmp(argv[i], _T("-cfgparam="), 10) == 0) {
			cfgfile_addcfgparam(argv[i] + 10);
		} else if (_tcscmp(argv[i], _T("-cfgparam")) == 0) {
			if (i + 1 == argc) {
				write_log (_T("Missing argument for '-cfgparam' option.\n"));
				cmdline_missing_operand = true;
				}
			else
				cfgfile_addcfgparam (argv[++i]);
		}
	}
}

static int diskswapper_cb (struct zfile *f, void *vrsd)
{
	auto* num = static_cast<int*>(vrsd);
	if (*num >= MAX_SPARE_DRIVES)
		return 1;
	int type = zfile_gettype(f);
	if (type == ZFILE_DISKIMAGE || type == ZFILE_EXECUTABLE) {
		_tcsncpy (currprefs.dfxlist[*num], zfile_getname (f), 255);
		(*num)++;
	}
	return 0;
}

static void parse_diskswapper (const TCHAR *s)
{
	TCHAR path[MAX_DPATH];
	int pathlen = 0;
	bool quoted = false;
	auto num = 0;

	for (int i = 0; ; i++) {
		TCHAR c = s[i];

		if (c == '\0' || (c == ',' && !quoted)) {
			// End of a path token (maybe)
			path[pathlen] = '\0';

			if (pathlen > 0 && num < MAX_SPARE_DRIVES) {
				// If this is a comma and the path doesn't exist as a file,
				// the comma is likely part of the filename — keep accumulating
				if (c == ',' && !zfile_exists(path)) {
					if (pathlen < MAX_DPATH - 1)
						path[pathlen++] = ',';
					continue;
				}

#ifdef AMIBERRY
				target_resolve_relative_path(path, MAX_DPATH);
#endif
				auto *expanded = target_expand_environment(path, nullptr, 0);
				const TCHAR *use_path = expanded ? expanded : path;

				if (!zfile_zopen(use_path, diskswapper_cb, &num)) {
					_tcsncpy(currprefs.dfxlist[num], use_path, 255);
					num++;
				}

				xfree(expanded);
			}

			pathlen = 0;

			if (c == '\0')
				break;
		} else if (c == '"') {
			quoted = !quoted;
		} else {
			if (pathlen < MAX_DPATH - 1)
				path[pathlen++] = c;
		}
	}
}

static TCHAR *parsetext (const TCHAR *s)
{
	if (*s == '"' || *s == '\'') {
		const auto c = *s++;
		auto* const d = my_strdup (s);
		for (unsigned int i = 0; i < _tcslen (d); i++) {
			if (d[i] == c) {
				d[i] = 0;
				break;
			}
		}
		return d;
	}
	return my_strdup(s);
}
static TCHAR *parsetextpath (const TCHAR *s)
{
	auto* const s2 = parsetext (s);
	auto* const s3 = target_expand_environment (s2, nullptr, 0);
	xfree(s2);
#ifdef AMIBERRY
	TCHAR resolved[MAX_DPATH];
	_tcsncpy(resolved, s3, MAX_DPATH - 1);
	resolved[MAX_DPATH - 1] = 0;
	if (target_resolve_relative_path(resolved, MAX_DPATH)) {
		xfree(s3);
		return my_strdup(resolved);
	}
#endif
	return s3;
}

// The archive types --autoload sends to WHDBooter: it mounts the archive itself
// as the game drive, and the archive filesystem reads LHA (.lha/.lzh) and LZX
// alike. --autoload names WHDLoad content explicitly; a positional .lzh/.lzx
// may be a packed disk image instead.
static bool is_whdload_archive_extension(const std::string& extension)
{
	return _tcsicmp(extension.c_str(), ".lha") == 0
		|| _tcsicmp(extension.c_str(), ".lzh") == 0
		|| _tcsicmp(extension.c_str(), ".lzx") == 0;
}

#ifdef AMIBERRY
static void register_cmdline_rp9_rom_sources(const int argc, TCHAR** argv)
{
	struct rom_directory_scan {
		std::string path;
		int key_count;
	};
	std::vector<rom_directory_scan> registered_directories;
	for (auto index = 1; index < argc; ++index) {
		if (argv[index][0] != '-')
			continue;

		if (argv[index][1] == 'r' || argv[index][1] == 'K') {
			const auto extended = argv[index][1] == 'K';
			const TCHAR* argument = argv[index] + 2;
			if (!argument[0]) {
				if (index + 1 >= argc)
					continue;
				argument = argv[++index];
			}

			auto* const path = parsetextpath(argument);
			if (path[0] && !rp9_register_rom_override(path)) {
				write_log(_T("%sKickstart override could not be registered for RP9 validation: %s\n"),
					extended ? _T("Extended ") : _T(""), path);
			}
			xfree(path);
			continue;
		}

		if (argv[index][1] == 's') {
			const TCHAR* argument = argv[index] + 2;
			if (!argument[0]) {
				if (index + 1 >= argc)
					continue;
				argument = argv[++index];
			}
			constexpr auto rom_path_prefix = _T("rom_path=");
			constexpr auto rom_path_prefix_length = 9;
			constexpr auto qualified_rom_path_prefix = TARGET_NAME _T(".rom_path=");
			constexpr auto qualified_rom_path_prefix_length = sizeof(TARGET_NAME _T(".rom_path=")) / sizeof(TCHAR) - 1;
			constexpr auto rom_file_prefix = _T("kickstart_rom_file=");
			constexpr auto rom_file_prefix_length = 19;
			constexpr auto rom_ext_file_prefix = _T("kickstart_ext_rom_file=");
			constexpr auto rom_ext_file_prefix_length = 23;

			const TCHAR* path_argument = nullptr;
			bool directory = false;
			if (_tcsnicmp(argument, rom_path_prefix, rom_path_prefix_length) == 0) {
				path_argument = argument + rom_path_prefix_length;
				directory = true;
			} else if (_tcsnicmp(argument, qualified_rom_path_prefix, qualified_rom_path_prefix_length) == 0) {
				path_argument = argument + qualified_rom_path_prefix_length;
				directory = true;
			} else if (_tcsnicmp(argument, rom_file_prefix, rom_file_prefix_length) == 0) {
				path_argument = argument + rom_file_prefix_length;
			} else if (_tcsnicmp(argument, rom_ext_file_prefix, rom_ext_file_prefix_length) == 0) {
				path_argument = argument + rom_ext_file_prefix_length;
			} else {
				continue;
			}

			auto* const path = parsetextpath(path_argument);
			if (directory) {
				// Autoload callers may repeat these options to restore preferences.
				// Retry if a later source added a key needed by an encrypted ROM.
				// The keyring only grows during this pre-scan.
				const auto previous_scan = std::find_if(registered_directories.begin(),
					registered_directories.end(), [path](const auto& scan) { return scan.path == path; });
				if (previous_scan != registered_directories.end()
					&& previous_scan->key_count == get_keyring()) {
					xfree(path);
					continue;
				}
				const auto registered = rp9_register_rom_directory(path);
				if (previous_scan != registered_directories.end())
					previous_scan->key_count = get_keyring();
				else
					registered_directories.push_back({ path, get_keyring() });
				if (registered > 0) {
					write_log(_T("RP9: registered %d ROM(s) from command-line ROM path '%s'\n"), registered, path);
				}
			} else if (path[0] && !rp9_register_rom_override(path)) {
				write_log(_T("Kickstart configuration override could not be registered for RP9 validation: %s\n"), path);
			}
			xfree(path);
		}
	}
}
#endif

std::string get_filename_extension(const TCHAR* filename)
{
	const std::string fName(filename);
	const auto pos = fName.rfind('.');
	if (pos == std::string::npos) // no extension
		return "";
	if (pos == 0) // . is at the front, not an extension
		return "";
	return fName.substr(pos, fName.length());
}

extern void set_last_active_config(const char* filename);
extern void set_last_active_config_from_media(const char* filename);

static bool cmdline_started;
// Set by parse_cmdline() when a command line argument replaces the default
// configuration source (config file, RP9 package, WHDLoad archive, CD image).
// --dump-config reports it in the header.
static TCHAR cmdline_config_source[MAX_DPATH];


#ifdef LIBRETRO
void reset_parse_cmdline()
{
	cmdline_started = false;
}
#endif

static void parse_cmdline (int argc, TCHAR **argv)
{
	auto firstconfig = true;
	auto loaded = false;

	// only parse command line when starting for the first time
	if (cmdline_started)
		return;
	cmdline_started = true;
#ifdef AMIBERRY
	// "./" paths typed on the command line stay relative to the working directory;
	// configuration files loaded from here switch back to the relative path base.
	struct cmdline_path_scope {
		bool previous = target_set_cmdline_path_mode(true);
		~cmdline_path_scope() { target_set_cmdline_path_mode(previous); }
	} const path_scope;
#endif

#ifdef AMIBERRY
	// RP9 validates required ROMs as soon as --autoload is parsed, so publish
	// every explicit override and ROM path before processing options in order.
	register_cmdline_rp9_rom_sources(argc, argv);
#endif

	for (auto i = 1; i < argc; i++) {
		if (_tcsncmp(argv[i], _T("-cli="), 5) == 0 || _tcsncmp(argv[i], _T("--cli="), 6) == 0) {
			console_emulation = 1;
			TCHAR *path = _tcschr(argv[i], _T('=')) + 1;
			if (path && path[0]) {
				_tcsncpy(console_path, path, MAX_DPATH - 1);
				console_path[MAX_DPATH - 1] = 0;
			}
			continue;
		}
		if (_tcscmp(argv[i], _T("-cli")) == 0 || _tcscmp(argv[i], _T("--cli")) == 0) {
			console_emulation = 1;
			// Check if next argument is a path (not starting with '-')
			if (i + 1 < argc && argv[i + 1][0] != _T('-')) {
				i++;
				_tcsncpy(console_path, argv[i], MAX_DPATH - 1);
				console_path[MAX_DPATH - 1] = 0;
			}
			continue;
		}
		if (!_tcsncmp(argv[i], _T("-diskswapper="), 13)) {
			parse_diskswapper(argv[i] + 13);
		}
		else if (_tcsncmp(argv[i], _T("-cfgparam="), 10) == 0) {
			;
		}
		else if (_tcscmp(argv[i], _T("-cfgparam")) == 0) {
			if (i + 1 < argc)
				i++;
		}
		else if (_tcscmp(argv[i], _T("--config")) == 0 || _tcscmp(argv[i], _T("-f")) == 0) {
			if (i + 1 == argc) {
				write_log(_T("Missing argument for '--config' option.\n"));
				cmdline_missing_operand = true;
				}
			else
			{
				auto* const txt = parsetextpath(argv[++i]);
				_tcsncpy(cmdline_config_source, txt, MAX_DPATH - 1);
				cmdline_config_source[MAX_DPATH - 1] = 0;
				currprefs.mountitems = 0;
				if (!target_cfgfile_load(&currprefs, txt,
					firstconfig
					? CONFIG_TYPE_ALL
					: CONFIG_TYPE_HARDWARE | CONFIG_TYPE_HOST | CONFIG_TYPE_NORESET, 0))
					cmdline_config_source_failed = true;
				xfree(txt);
				firstconfig = false;
				config_loaded = true;
			}
			loaded = true;
		}
		else if (_tcscmp(argv[i], _T("--model")) == 0) {
			if (i + 1 == argc) {
				write_log(_T("Missing argument for '--model' option.\n"));
				cmdline_missing_operand = true;
				}
			else
			{
				auto* const txt = parsetextpath(argv[++i]);
				if (_tcscmp(txt, _T("A500")) == 0)
				{
					bip_a500(&currprefs, 130);
				}
				else if (_tcscmp(txt, _T("A500P")) == 0)
				{
					bip_a500plus(&currprefs, -1);
				}
				else if (_tcscmp(txt, _T("A600")) == 0)
				{
					bip_a600(&currprefs, -1);
				}
				else if (_tcscmp(txt, _T("A1000")) == 0)
				{
					bip_a1000(&currprefs, -1);
				}
				else if (_tcscmp(txt, _T("A2000")) == 0)
				{
					bip_a2000(&currprefs, 130);
				}
				else if (_tcscmp(txt, _T("A3000")) == 0)
				{
					bip_a3000(&currprefs, -1);
				}
				else if (_tcscmp(txt, _T("A1200")) == 0)
				{
					bip_a1200(&currprefs, -1);
				}
				else if (_tcscmp(txt, _T("A4000")) == 0)
				{
					bip_a4000(&currprefs, -1);
				}
				else if (_tcscmp(txt, _T("CD32")) == 0)
				{
					bip_cd32(&currprefs, -1);
				}
				else if (_tcscmp(txt, _T("CDTV")) == 0)
				{
					bip_cdtv(&currprefs, -1);
				}
			}
		}
#ifndef LIBRETRO
		// Applies a Quickstart preset (model[:config[:compatibility]], for
		// example a1200:1:1) through the shared settings layer; combined
		// with --dump-config it shows the configuration the preset produces.
		// The libretro core has no settings layer; RetroArch chooses models
		// through its own core options.
		else if (_tcscmp(argv[i], _T("--apply-preset")) == 0) {
			if (i + 1 == argc) {
				write_log(_T("Missing argument for '--apply-preset' option.\n"));
				cmdline_missing_operand = true;
			}
			else
			{
				auto* const txt = parsetextpath(argv[++i]);
				TCHAR spec[64] = {};
				_tcsncpy(spec, txt, sizeof spec / sizeof(TCHAR) - 1);
				xfree(txt);
				TCHAR original[64];
				_tcscpy(original, spec);
				// model[:config[:compatibility]]: every part must parse
				// completely and lie within the preset's ranges, so a typo
				// cannot silently produce another machine.
				auto parse_part = [](const TCHAR* text, int& out) {
					if (!text[0])
						return false;
					TCHAR* end = nullptr;
					const long value = _tcstol(text, &end, 10);
					if (*end || value < 0 || value > 255)
						return false;
					out = static_cast<int>(value);
					return true;
				};
				TCHAR* config_part = _tcschr(spec, ':');
				TCHAR* compa_part = nullptr;
				if (config_part) {
					*config_part++ = 0;
					compa_part = _tcschr(config_part, ':');
					if (compa_part)
						*compa_part++ = 0;
				}
				const amiberry_settings_preset* preset = amiberry_settings_preset_find(spec);
				int config = 0;
				int compatibility = preset ? std::min(1, preset->compatibility_max) : 0;
				int model = -1;
				const bool valid = preset
					&& (!config_part || parse_part(config_part, config))
					&& (!compa_part || parse_part(compa_part, compatibility))
					&& amiberry_settings::check_preset(spec, config, compatibility, model) == AMIBERRY_SETTINGS_OK;
				if (!valid) {
					write_log(_T("Invalid preset '%s' for '--apply-preset' (model[:config[:compatibility]] within the preset's ranges).\n"),
						original);
					cmdline_missing_operand = true;
				} else {
					amiberry_settings::apply_preset(currprefs, model, config, compatibility, false);
				}
			}
		}
#endif
		else if (_tcscmp(argv[i], _T("--statefile")) == 0) {
			if (i + 1 == argc) {
				write_log(_T("Missing argument for '--statefile' option.\n"));
				cmdline_missing_operand = true;
				}
			else
			{
				auto* const txt = parsetextpath(argv[++i]);
#ifdef AMIBERRY
				// We have a secondary check in Amiberry for the existence of the file
				// This allows us to pass the filename without the full path, and it will
				// check in the defined savesates directory as well for it.
				if (my_existsfile2(txt))
				{
					savestate_state = STATE_DORESTORE;
					_tcscpy(savestate_fname, txt);
				}
				else
				{
					get_savestate_path(savestate_fname, MAX_DPATH - 1);
					strncat(savestate_fname, txt, MAX_DPATH - 1);
					savestate_state = STATE_DORESTORE;
				}
				set_last_active_config(txt);
				xfree(txt);
#endif
			}
			loaded = true;
		}
		// Auto-load RP9, WHDLoad or CD content.
		else if (_tcscmp(argv[i], _T("--autoload")) == 0)
		{
			if (i + 1 == argc) {
				write_log(_T("Missing argument for '--autoload' option.\n"));
				cmdline_missing_operand = true;
				}
			else
			{
				auto* const txt = parsetextpath(argv[++i]);
				_tcsncpy(cmdline_config_source, txt, MAX_DPATH - 1);
				cmdline_config_source[MAX_DPATH - 1] = 0;
				const auto txt2 = get_filename_extension(txt); // Extract the extension from the string  (incl '.')
				if (_tcsicmp(txt2.c_str(), ".rp9") == 0)
				{
					write_log("RP9... %s\n", txt);
					if (target_cfgfile_load(&currprefs, txt, CONFIG_TYPE_ALL, 0))
						config_loaded = true;
					else
						cmdline_config_source_failed = true;
				}
				else if (is_whdload_archive_extension(txt2))
				{
					write_log("WHDLoad... %s\n", txt);
					add_file_to_mru_list(lstMRUWhdloadList, std::string(txt));
					whdload_prefs.whdload_filename = std::string(txt);
					whdload_auto_prefs(&currprefs, txt);
				}
				else if (_tcsicmp(txt2.c_str(), ".cue") == 0
					|| _tcsicmp(txt2.c_str(), ".iso") == 0
					|| _tcsicmp(txt2.c_str(), ".chd") == 0)
				{
					write_log("CDTV/CD32... %s\n", txt);
					add_file_to_mru_list(lstMRUCDList, std::string(txt));
					cd_auto_prefs(&currprefs, txt);
				}
				else {
					write_log("Unknown extension for autoload... %s\n", txt);
					// The requested media type cannot provide preferences;
					// dumping defaults under its name would be misleading.
					cmdline_config_source_failed = true;
				}
				xfree(txt);
				loaded = true;
			}
		}
		else if (_tcscmp(argv[i], _T("--log")) == 0) {
			// write_log() console output goes to stdout and would interleave
			// with the serialized configuration; --dump-config ignores --log.
			if (!amiberry_dump_config_mode)
				console_logging = 1;
		}
		else if (_tcscmp(argv[i], _T("--rescan-roms")) == 0)
		{
			// already handled during the early platform startup scan
		}
#ifdef AMIBERRY_NATIVE_UI_TESTS
		else if (_tcsncmp(argv[i], _T("--native-ui-tests="), 18) == 0)
		{
			// handled in amiberry_main(); the tests run in gui_init()
		}
#endif
		else if (_tcscmp(argv[i], _T("-s")) == 0)
		{
			if (i + 1 == argc) {
				write_log(_T("Missing argument for '-s' option.\n"));
				cmdline_missing_operand = true;
				}
			else
				cfgfile_parse_line(&currprefs, argv[++i], 0);
		} else if (_tcscmp(argv[i], _T("--cdimage")) == 0) {
			if (i + 1 == argc) {
				write_log(_T("Missing argument for '--cdimage' option.\n"));
				cmdline_missing_operand = true;
				}
			else
			{
				auto* const txt = parsetextpath(argv[++i]);
				// A CD image attaches media on top of the current
				// configuration; it is not a configuration source itself.
				cmdline_config_source[0] = 0;
				auto* const txt2 = xmalloc(TCHAR, _tcslen(txt) + 7);
				_tcscpy(txt2, txt);
				if (_tcsrchr(txt2, ',') == nullptr)
					_tcscat(txt2, _T(",image"));
				cfgfile_parse_option(&currprefs, _T("cdimage0"), txt2, 0);
				set_last_active_config_from_media(txt);
				xfree(txt2);
				xfree(txt);
			}
			loaded = true;
		} else if (_tcscmp(argv[i], _T("-h")) == 0 || _tcscmp(argv[i], _T("--help")) == 0) {
			usage();
		} else if (argv[i][0] == '-' && argv[i][1] != '\0') {
			const TCHAR* arg = argv[i] + 2;
			const int extra_arg = *arg == '\0';
			if (extra_arg)
				arg = i + 1 < argc ? argv[i + 1] : nullptr;
			const auto ret = parse_cmdline_option(&currprefs, argv[i][1], arg);
			if (ret == -1)
				usage();
			if (ret && extra_arg)
				i++;
		} else if (!loaded) {
			auto* const txt = parsetextpath(argv[i]);
			_tcsncpy(cmdline_config_source, txt, MAX_DPATH - 1);
			cmdline_config_source[MAX_DPATH - 1] = 0;
			const auto txt2 = get_filename_extension(txt); // Extract the extension from the string  (incl '.')
#ifdef AMIBERRY
			if (_tcsicmp(txt2.c_str(), ".rp9") == 0)
			{
				write_log("RP9... %s\n", txt);
				if (target_cfgfile_load(&currprefs, txt, CONFIG_TYPE_ALL, 0)) {
					config_loaded = true;
					currprefs.start_gui = false;
				}
				else
					cmdline_config_source_failed = true;
			}
			// Only .lha: an LZX- or LZH-packed disk image goes to DF0: below.
			else if (_tcsicmp(txt2.c_str(), ".lha") == 0)
			{
				write_log("WHDLoad... %s\n", txt);
				add_file_to_mru_list(lstMRUWhdloadList, std::string(txt));
				whdload_prefs.whdload_filename = std::string(txt);
				whdload_auto_prefs(&currprefs, txt);
			}
			else if (_tcscmp(txt2.c_str(), ".uss") == 0)
			{
				// A statefile is not a configuration source; drop the
				// positional path recorded above.
				cmdline_config_source[0] = 0;
				write_log("Statefile... %s\n", txt);
				if (my_existsfile2(txt))
				{
					savestate_state = STATE_DORESTORE;
					_tcscpy(savestate_fname, txt);
					currprefs.start_gui = false;
				}
				else
				{
					get_savestate_path(savestate_fname, MAX_DPATH - 1);
					strncat(savestate_fname, txt, MAX_DPATH - 1);
					savestate_state = STATE_DORESTORE;
					currprefs.start_gui = false;
				}
				set_last_active_config(txt);
			}
			else if (_tcscmp(txt2.c_str(), ".cue") == 0
				|| _tcscmp(txt2.c_str(), ".iso") == 0
				|| _tcscmp(txt2.c_str(), ".chd") == 0)
			{
				write_log("CDTV/CD32... %s\n", txt);
				add_file_to_mru_list(lstMRUCDList, std::string(txt));
				cd_auto_prefs(&currprefs, txt);
			}
			else if (_tcsicmp(txt2.c_str(), ".adf") == 0
				|| _tcsicmp(txt2.c_str(), ".adz") == 0
				|| _tcsicmp(txt2.c_str(), ".dms") == 0
				|| _tcsicmp(txt2.c_str(), ".ipf") == 0
				|| _tcsicmp(txt2.c_str(), ".zip") == 0
				|| _tcsicmp(txt2.c_str(), ".7z") == 0
				)
			{
				write_log("Floppy... %s\n", txt);

				// Check if a config file exists with the same name as the disk image
				auto full_path = std::string(txt);
				std::filesystem::path p(full_path);
				std::string filename = p.filename().string();

				std::string config_extension = "uae";
				const std::size_t pos = filename.find_last_of('.');
				if (pos != std::string::npos) {
					filename = filename.substr(0, pos).append(".").append(config_extension);
				}
				else {
					// No extension found
					filename += "." + config_extension;
				}

				std::string config_full_path = get_configuration_path() + filename;
			if (my_existsfile2(config_full_path.c_str()))
			{
				write_log("Loading configuration file %s\n", config_full_path.c_str());
				_tcsncpy(cmdline_config_source, config_full_path.c_str(), MAX_DPATH - 1);
				cmdline_config_source[MAX_DPATH - 1] = 0;
				currprefs.mountitems = 0;
				if (!target_cfgfile_load(&currprefs, config_full_path.c_str(),
					firstconfig
					? CONFIG_TYPE_ALL
					: CONFIG_TYPE_HARDWARE | CONFIG_TYPE_HOST | CONFIG_TYPE_NORESET, 0))
					cmdline_config_source_failed = true;
				currprefs.start_gui = false;
				config_loaded = true;
			}
			else
			{
				write_log("No configuration file found for %s, inserting disk in DF0: with default settings\n", txt);
				// A plain disk image is not a configuration source; drop
				// the positional path recorded above.
				cmdline_config_source[0] = 0;
				disk_insert(0, txt);
				set_last_active_config_from_media(txt);
				currprefs.start_gui = false;
			}
		}
#endif
			else
			{
				auto* const z = zfile_fopen(txt, _T("rb"), ZFD_NORMAL);
				if (z) {
					const auto type = zfile_gettype(z);
					zfile_fclose(z);
					if (type == ZFILE_CONFIGURATION) {
						_tcsncpy(cmdline_config_source, txt, MAX_DPATH - 1);
						cmdline_config_source[MAX_DPATH - 1] = 0;
						currprefs.mountitems = 0;
						if (!target_cfgfile_load(&currprefs, txt, CONFIG_TYPE_ALL, 0))
							cmdline_config_source_failed = true;
						config_loaded = true;
					}
					else if (type == ZFILE_STATEFILE) {
						// A statefile is not a configuration source; drop
						// the positional path recorded above.
						cmdline_config_source[0] = 0;
						savestate_state = STATE_DORESTORE;
						_tcscpy(savestate_fname, txt);
					}
					else if (type == ZFILE_DISKIMAGE) {
						// A floppy image the extension list above does not
						// name (.scp, .fdi, an extensionless ADF, ...).
						write_log("Floppy... %s\n", txt);
						cmdline_config_source[0] = 0;
						disk_insert(0, txt);
						set_last_active_config_from_media(txt);
						currprefs.start_gui = false;
					}
					else {
						// Openable media of another type is not a
						// configuration source either.
						cmdline_config_source[0] = 0;
					}
				}
				else {
					// The positional file cannot be opened at all: treat it
					// like -f with a missing file rather than dumping
					// defaults under its name.
					cmdline_config_source_failed = true;
				}
			}
			xfree(txt);
		}
		else
		{
			printf("Unknown option %s\n", argv[i]);
			usage();
		}
	}
}

static void parse_cmdline_and_init_file(int argc, TCHAR **argv)
{
	_tcscpy (optionsfile, _T(""));

	write_log("Command line parameters:");
	for (int i = 0; i < argc; i++)
	{
		write_log(" %s", argv[i]);
	}
	write_log("\n");

	parse_cmdline_2(argc, argv);

	_tcscat(optionsfile, restart_config);

	if (my_existsfile2(optionsfile))
	{
		if (!target_cfgfile_load(&currprefs, optionsfile, CONFIG_TYPE_DEFAULT, default_config)) {
			write_log(_T("failed to load config '%s'\n"), optionsfile);
		}
		else
		{
			config_loaded = true;
		}
	}

	parse_cmdline(argc, argv);

	fixup_prefs(&currprefs, false);
}

#ifdef AMIBERRY
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
extern void rp9_cleanup();
// --dump-config entry point: resolve currprefs exactly as a normal start would
// and print the result to stdout, without starting the emulator. The sequence
// mirrors real_main2()/parse_cmdline_and_init_file(): built-in defaults, the
// default configuration (if present), command line overrides (-f/-s/--model/
// ...), then fixup_prefs() -- so the dump shows what the emulator settled on,
// including the silent corrections fixup_prefs applies.
int dump_config_and_exit(int argc, TCHAR* argv[])
{
#ifdef _WIN32
	// Redirected stdout stays in text mode on Windows, translating every LF
	// in the dump to CRLF and breaking the byte-for-byte comparison with a
	// saved .uae. Switch the stream to binary before emitting anything.
	fflush(stdout);
	_setmode(_fileno(stdout), _O_BINARY);
#endif
	default_prefs(&currprefs, true, 0);
	fixup_prefs(&currprefs, true);

	parse_cmdline_2(argc, argv);

	TCHAR default_config_path[MAX_DPATH] = {};
	get_configuration_path(default_config_path, sizeof default_config_path / sizeof(TCHAR));
	_tcscat(default_config_path, OPTIONSFILENAME);
	_tcscat(default_config_path, _T(".uae"));
	const bool have_default_config = my_existsfile2(default_config_path) != 0;
	bool default_config_load_failed = false;
	if (have_default_config) {
		if (!target_cfgfile_load(&currprefs, default_config_path, CONFIG_TYPE_DEFAULT, 1)) {
			write_log(_T("failed to load config '%s'\n"), default_config_path);
			default_config_load_failed = true;
		}
	}

	// Corrections logged against configurations that the command line is about
	// to replace (the normalised defaults, and the default configuration when
	// a -f config follows) are noise: only the fixes applied to the final
	// resolution belong on stderr.
	error_log(nullptr);
	parse_cmdline(argc, argv);
	fixup_prefs(&currprefs, false);

	// parse_cmdline() records whatever command line argument replaced the
	// default configuration source: -f/--config, a positional config, or an
	// autoloaded RP9/WHDLoad/CD package.
	const TCHAR* config_file = cmdline_config_source[0] ? cmdline_config_source : nullptr;
	// An RP9 package (--autoload, -f or positional) extracts its media into a
	// temporary directory during resolution. The resolved preferences already
	// carry the media paths, so remove the tree now: this covers every exit
	// path below, not just the success path.
	rp9_cleanup();
	if (cmdline_config_source_failed) {
		fprintf(stderr, "--dump-config: failed to load '%s'; refusing to dump, since the\n"
			"result would show unrelated settings as if they came from that file.\n",
			cmdline_config_source);
		return 1;
	}
	if (default_config_load_failed && !config_file) {
		// The default configuration is what these preferences claim to come
		// from; with it unreadable, the dump would present unrelated settings
		// under its name. An explicit configuration source replaces it, so a
		// failed default only matters when nothing else was loaded.
		fprintf(stderr, "--dump-config: failed to load the default configuration '%s';\n"
			"refusing to dump unrelated settings under its name.\n", default_config_path);
		return 1;
	}
	if (cmdline_missing_operand) {
		// A required option argument was absent; the dump would look like a
		// valid defaults dump while the command line was malformed.
		fprintf(stderr, "--dump-config: incomplete command line (an option was missing its argument);\n"
			"refusing to dump.\n");
		return 1;
	}

	printf("; --dump-config: resolved configuration (currprefs after fixup_prefs)\n");
	printf("; %s\n", get_version_string().c_str());
	printf("; default configuration: %s\n",
		have_default_config ? default_config_path : _T("(not found)"));
	printf("; configuration file: %s\n",
		config_file ? config_file
		: (have_default_config ? default_config_path : _T("(built-in defaults)")));
	fflush(stdout);

	if (!cfgfile_dump_config(&currprefs, 0)) {
		fprintf(stderr, "--dump-config: failed to serialise the resolved configuration.\n");
		return 1;
	}
	// A buffered write can still fail here (full disk, closed pipe); without
	// this check the dump would exit successfully with truncated output.
	if (fflush(stdout) != 0) {
		fprintf(stderr, "--dump-config: writing the configuration to stdout failed.\n");
		return 1;
	}

	if (is_error_log()) {
		TCHAR* const corrections = get_error_log();
		if (corrections && corrections[0])
			fprintf(stderr, "; corrections applied to the resolved configuration:\n%s", corrections);
		xfree(corrections);
	}
	// Entries no parser took (the dump echoes them back as they were):
	// reported, so a key the writer spells differently from the parser
	// does not pass for a stored setting.
	bool unknown_reported = false;
	for (const struct strlist* line = currprefs.all_lines; line; line = line->next) {
		if (!line->unknown)
			continue;
		if (!unknown_reported) {
			fprintf(stderr, "; unknown configuration entries:\n");
			unknown_reported = true;
		}
		fprintf(stderr, "%s=%s\n", line->option, line->value ? line->value : _T(""));
	}
	return 0;
}
#endif

/* Okay, this stuff looks strange, but it is here to encourage people who
* port UAE to re-use as much of this code as possible. Functions that you
* should be using are do_start_program () and do_leave_program (), as well
* as real_main (). Some OSes don't call main () (which is braindamaged IMHO,
* but unfortunately very common), so you need to call real_main () from
* whatever entry point you have. You may want to write your own versions
* of start_program () and leave_program () if you need to do anything special.
* Add #ifdefs around these as appropriate.
*/
static void do_start_program ()
{
	if (quit_program == -UAE_QUIT)
		return;
	/* Do a reset on startup. Whether this is elegant is debatable. */
	inputdevice_updateconfig (&changed_prefs, &currprefs);
	if (quit_program >= 0)
		quit_program = UAE_RESET;
#ifdef WITH_LUA
	uae_lua_loadall ();
#endif
	try
	{
		emulating = 1;
		m68k_go (1);
	}
	catch (...)
	{
		write_log("An exception was thrown while running m68k_go!\n");
	}
}

static void start_program ()
{
	do_start_program ();
}

static void leave_program ()
{
	do_leave_program ();
}

long get_file_size(const std::string& filename)
{
	// Not stat(): sysdeps.h redefines it as posixemu_stat(), whose STAT
	// argument is not `struct stat` on every target (it is _stat64 under
	// MinGW), so the plain POSIX spelling does not compile everywhere.
	std::error_code ec;
	const auto size = std::filesystem::file_size(filename, ec);
	return ec ? -1 : static_cast<long>(size);
}

// In case of error, print the error code and close the application
void check_error_sdl(const bool check, const char* message)
{
	if (check)
	{
		std::cout << message << " " << SDL_GetError() << '\n';
		SDL_Quit();
		exit(-1);
	}
}

static int real_main2 (int argc, TCHAR **argv)
{
	set_config_changed();
	if (restart_config[0]) {
		default_prefs (&currprefs, true, 0);
		fixup_prefs (&currprefs, true);
	}

	if (!graphics_setup()) {
		abort();
	}

	event_init();

	if (restart_config[0]) {
		parse_cmdline_and_init_file(argc, argv);
	} else {
		copy_prefs(&changed_prefs, &currprefs);
	}

	if (!machdep_init()) {
		restart_program = 0;
		return -1;
	}

	if (console_emulation) {
		consolehook_config (&currprefs, console_path[0] ? console_path : NULL);
		fixup_prefs (&currprefs, true);
	}

	if (! setup_sound ()) {
		write_log (_T("Sound driver unavailable: Sound output disabled\n"));
		currprefs.produce_sound = 0;
	}
	inputdevice_init ();

	copy_prefs(&currprefs, &changed_prefs);
	inputdevice_updateconfig(&currprefs, &changed_prefs);
	inputdevice_config_change();

	no_gui = ! currprefs.start_gui;
	if (restart_program == 2 || restart_program == 4)
		no_gui = true;
	else if (restart_program == 3)
		no_gui = false;
	restart_program = 0;
	if (! no_gui) {
		const auto err = gui_init ();
		copy_prefs(&changed_prefs, &currprefs);
		set_config_changed ();
		if (err == -1) {
			write_log (_T("Failed to initialize the GUI\n"));
			return -1;
		} else if (err == -2) {
			return 1;
		}
	}
	rp9_cleanup_unused();

#ifndef LIBRETRO
	if (amiberry_options.update_check && get_update_method() != UpdateMethod::DISABLED) {
		const auto channel = amiberry_options.update_channel == 1
			? UpdateChannel::Preview : UpdateChannel::Stable;
		start_async_update_check(channel);
	}
#endif

	memset (&gui_data, 0, sizeof gui_data);
	gui_data.cd = -1;
	gui_data.hd = -1;
	gui_data.net = -1;
	gui_data.md = (currprefs.cs_cd32nvram || currprefs.cs_cdtvram) ? 0 : -1;

#ifdef JIT
	compiler_init();
#endif
#ifdef NATMEM_OFFSET
	if (!init_shm ()) {
		if (currprefs.start_gui)
			uae_restart(&currprefs, -1, nullptr);
		return 0;
	}
#endif
#ifdef WITH_LUA
	uae_lua_init ();
#endif

	fixup_prefs (&currprefs, true);
#ifdef RETROPLATFORM
	rp_fixup_options (&currprefs);
#endif
	uaerandomizeseed();
	copy_prefs(&currprefs, &changed_prefs);
	target_run ();
	/* force sound settings change */
	currprefs.produce_sound = 0;

#ifdef SAVESTATE
	savestate_init ();
#endif
	keybuf_init (); /* Must come after init_joystick */

#ifdef DEBUGGER
	disasm_init();
#endif
	memory_hardreset (2);
	memory_reset ();

#ifdef AUTOCONFIG
	native2amiga_install ();
#endif
	custom_init (); /* Must come after memory_init */
#ifdef SERIAL_PORT
	serial_init ();
#endif
	DISK_init ();
#ifdef WITH_PPC
	uae_ppc_reset(true);
#endif

	reset_frame_rate_hack ();
	init_m68k (); /* must come after reset_frame_rate_hack (); */

	if (graphics_init (true)) {
	// This never gets triggered anyway, debuggable always returns 0 in WinUAE
//#ifdef DEBUGGER
//		setup_brkhandler ();
//		if (currprefs.start_debugger && debuggable ())
//			activate_debugger ();
//#endif
		if (!init_audio ()) {
			if (sound_available && currprefs.produce_sound > 1) {
				write_log (_T("Sound driver unavailable: Sound output disabled\n"));
			}
			currprefs.produce_sound = 0;
		}
		start_program ();
	}
	return 0;
}

void real_main (int argc, TCHAR **argv)
{
	restart_program = 1;

	get_configuration_path (restart_config, sizeof restart_config / sizeof (TCHAR));
	_tcscat (restart_config, OPTIONSFILENAME);
	_tcscat(restart_config, ".uae");
	default_config = 1;

	while (restart_program) {
		if (restart_with_pending) {
			copy_prefs(&restart_pending_prefs, &currprefs);
			restart_with_pending = false;
		}
		copy_prefs(&currprefs, &changed_prefs);
		const auto ret = real_main2 (argc, argv);
		if (ret == 0 && quit_to_gui)
			restart_program = 1;
		leave_program ();
		quit_program = 0;
	}
	zfile_exit ();
}

#ifndef NO_MAIN_IN_MAIN_C
int main (int argc, TCHAR **argv)
{
	if (has_cmdline_option(argc, argv, _T("--log"))) {
		console_logging = 1;
	}
	if (has_cmdline_option(argc, argv, _T("--jit-selftest"))) {
		return run_jit_selftest_cli();
	}

	real_main (argc, argv);
	return 0;
}
#endif
