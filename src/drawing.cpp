
/*
* UAE - The Un*x Amiga Emulator
*
* Screen drawing functions
*
* Copyright 1995-2000 Bernd Schmidt
* Copyright 1995 Alessandro Bissacco
* Copyright 2000-2026 Toni Wilen
* 
* Complete rewrite 2024-2025
*/

#include "sysconfig.h"
#include "sysdeps.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>

#include "options.h"
#include "threaddep/thread.h"
#include "uae.h"
#include "memory.h"
#include "custom.h"
#include "xwin.h"
#include "gui.h"
#include <atomic>
#include "picasso96.h"
#include "drawing.h"
#include "savestate.h"
#include "statusline.h"
#include "inputdevice.h"
#include "debug.h"
#ifdef CD32
#include "cd32_fmv.h"
#endif
#ifdef WITH_SPECIALMONITORS
#include "specialmonitors.h"
#endif
#include "devices.h"
#include "gfxboard.h"
#ifdef AMIBERRY
#include "perf_monitor.h"
// osdep/dmabuf_surface.h: wait for the GPU to finish reading the frame
// surface before writing the next frame into it.
void dmabuf_surface_reclaim();
#endif

#if defined(CPU_AARCH64)
#include <arm_neon.h>
#define HAVE_NEON 1
#elif defined(CPU_x86_64)
#include <immintrin.h>
#define HAVE_SSE2 1
#endif

#define ENABLE_MULTITHREADED_DENISE 1

int multithread_enabled = 1;
#define MULTITHREADED_DENISE (ENABLE_MULTITHREADED_DENISE && multithread_enabled != 0)

#define BLANK_COLOR 0x000000
#define BLANK_COLOR_EDGE 0x000000

#if 0
#define DEBUG_TVOVERSCAN_H_GRAYSCALE_LEFT 0x22
#define DEBUG_TVOVERSCAN_H_GRAYSCALE_RIGHT 0x44
#define DEBUG_TVOVERSCAN_V_GRAYSCALE 0x88
#define DEBUG_LOL_COLOR 0x006600
#else
#define DEBUG_TVOVERSCAN_H_GRAYSCALE_LEFT 0x0
#define DEBUG_TVOVERSCAN_H_GRAYSCALE_RIGHT 0x0
#define DEBUG_TVOVERSCAN_V_GRAYSCALE 0x0
#define DEBUG_LOL_COLOR 0x000000
#endif

#define DEBUG_ALWAYS_UNALIGNED_DRAWING 0

#define AUTOSCALE_SPRITES 1
#define LOL_SHIFT_COLORS 0
#define GENLOCK_EXTRA_CLEAR 8
#define MAX_RGA_OVERLAPPING_CYCLES 5

uae_u8 *xlinebuffer, *xlinebuffer2;
uae_u8 *xlinebuffer_genlock;
static uae_u8 *xlinebuffer_start, *xlinebuffer_end;
static uae_u8 *xlinebuffer2_start, *xlinebuffer2_end;
static uae_u8 *xlinebuffer_genlock_start, *xlinebuffer_genlock_end;

static uae_u8 *row_map_genlock_buffer;
static uae_u8 row_tmp8[MAX_PIXELS_PER_LINE * 32 / 8];
static uae_u8 row_tmp8g[MAX_PIXELS_PER_LINE * 32 / 8];
static int max_drawn_amiga_line;
uae_u8 *row_map_color_burst_buffer;

static uae_sem_t write_sem, read_sem;

struct denise_rga_queue
{
	int type;
	int vpos;
	int linear_vpos;
	int linear_vpos_vb_start;
	int linear_vpos_vb_end;
	int gfx_ypos;
	nln_how how;
	uae_u32 linecnt;
	int startpos, endpos;
	int startcycle, endcycle;
	int skip_start;
	int skip_end;
	int dtotal;
	int calib_start;
	int calib_len;
	bool lol;
	int hdelay;
	bool blanked;
	uae_s8 borderline;
	uae_u16 strobe;
	int strobe_pos;
	int erase;
	bool finalseg;
	struct linestate *ls;
	uae_u16 reg;
	uae_u64 val;
};

static volatile uae_atomic rga_queue_read, rga_queue_write;
static volatile int denise_thread_state;
static struct denise_rga_queue rga_queue[DENISE_RGA_SLOT_CHUNKS];
static struct denise_rga_queue temp_line;
static struct denise_rga_queue *this_line;
static volatile bool thread_debug_lock;
static bool full_line_draw;

static void denise_handle_quick_strobe(uae_u16 strobe, int offset, int vpos);
static void draw_denise_vsync(int);
static void denise_update_reg(uae_u16 reg, uae_u64 v, uae_u32 linecnt);
static void draw_denise_line(int gfx_ypos, nln_how how, uae_u32 linecnt, int startpos, int startcycle, int endcycle, int skip_start, int skip_end, int dtotal,
	int calib_start, int calib_len, bool lol, int hdelay, bool blanked, uae_s8 borderline, bool finalseg, struct linestate *ls);

static void matchsprites2(int cnt);
static void matchsprites2_aga(int cnt);
static void sprwrite(int reg, uae_u16 v);
static void sprwrite_64(int reg, uae_u64 v);
// 0 = SPRxPOS/CTL, 1 = SPRxDATx
static int spr_unalign_reg[2];
static uae_u16 spr_unalign_val[2];
static uae_u64 spr_unalign_val64[2];
static void set_strlong(void);

static void flush_sprite_writes(void)
{
	if (spr_unalign_reg[0]) {
		sprwrite(spr_unalign_reg[0] - 0x140, spr_unalign_val[0]);
		spr_unalign_reg[0] = 0;
	}
	if (spr_unalign_reg[1]) {
		if (aga_mode) {
			sprwrite_64(spr_unalign_reg[1] - 0x140, spr_unalign_val64[1]);
		} else {
			sprwrite(spr_unalign_reg[1] - 0x140, spr_unalign_val[1]);
		}
		spr_unalign_reg[1] = 0;
	}
}

static void quick_denise_rga(uae_u32 linecnt, int startpos, int endpos)
{
	int pos = startpos;
	endpos++;
	endpos &= DENISE_RGA_SLOT_MASK;
	while (pos != endpos) {
		struct denise_rga *rd = &rga_denise[pos];
		if (rd->line == linecnt) {
			if (rd->rga != 0x1fe && (rd->rga < 0x38 || rd->rga >= 0x40)) {
				denise_update_reg(rd->rga, rd->v64, linecnt);
				flush_sprite_writes();
			}
			if (rd->rga == 0x03e) {
				set_strlong();
			}
		}
		pos++;
		pos &= DENISE_RGA_SLOT_MASK;
	}
}

static void update_overlapped_cycles(int endpos)
{
	for (int i = 0; i <= MAX_RGA_OVERLAPPING_CYCLES; i++) {
		struct denise_rga *rga = &rga_denise[(endpos - i) & DENISE_RGA_SLOT_MASK];
		rga->line++;
	}
}

static void read_denise_line_queue(void)
{
	bool nolock = false;

	while (rga_queue_read == rga_queue_write) {
		uae_sem_wait(&write_sem);
		if (denise_thread_state != 1) {
			return;
		}
	}

	struct denise_rga_queue *q = &rga_queue[rga_queue_read & DENISE_RGA_SLOT_CHUNKS_MASK];
	this_line = q;
	bool next = false;

	//evt_t t1 = read_processor_time();

#if 0
	sleep_millis(1);
#endif


	if (q->type == 0) {
		draw_denise_line(q->gfx_ypos, q->how, q->linecnt, q->startpos, q->startcycle, q->endcycle, q->skip_start, q->skip_end, q->dtotal,
			q->calib_start, q->calib_len, q->lol, q->hdelay, q->blanked, q->borderline, q->finalseg, q->ls);
		next = q->finalseg;
	} else if (q->type == 1) {
		draw_denise_bitplane_line_fast(q->gfx_ypos, q->how, q->ls);
	} else if (q->type == 2) {
		draw_denise_border_line_fast(q->gfx_ypos, q->blanked, q->how, q->ls);
	} else if (q->type == 3) {
		quick_denise_rga(q->linecnt, q->startpos, q->endpos);
	} else if (q->type == 4) {
		denise_handle_quick_strobe(q->strobe, q->strobe_pos, q->vpos);
		next = true;
		nolock = true;
	} else if (q->type == 5) {
		draw_denise_vsync(q->erase);
		nolock = true;
	} else if (q->type == 6) {
		denise_update_reg(q->reg, q->val, q->linecnt);
		nolock = true;
	} else if (q->type == 7) {
		if (q->val) {
			denise_store_registers();
		} else {
			denise_restore_registers();
		}
	}

	if (!nolock) {
		if (!thread_debug_lock) {
			write_log("read_denise_line_queue: queue processed without lock!\n");
		}
	}

	//evt_t t2 = read_processor_time();

	//write_log("%lld ", (t2 - t1));

	if (next) {
		update_overlapped_cycles(q->endpos);
	}

	if (!nolock) {
		if (!thread_debug_lock) {
			write_log("read_denise_line_queue: queue lock was released during draw!\n");
		}
	}

	atomic_inc(&rga_queue_read);

	uae_sem_post(&read_sem);
}

static int denise_thread(void *v)
{
	denise_thread_state = 1;
	while(denise_thread_state == 1) {
		read_denise_line_queue();
	}
	denise_thread_state = -1;
	return 0;
}

static bool denise_locked;

static bool denise_lock(void)
{
	draw_denise_line_queue_flush();

	if (denise_locked) {
		return true;
	}

	int monid = 0;
	struct amigadisplay *ad = &adisplays[monid];
	struct vidbuf_description *vidinfo = &ad->gfxvidinfo;
	struct vidbuffer *vb = &vidinfo->drawbuffer;

	if (!vb->locked) {
		if (!lockscr(vb, false, display_reset > 0)) {
			notice_screen_contents_lost(monid);
			return false;
		}
	}
	denise_locked = true;
	return true;
}

struct amigadisplay adisplays[MAX_AMIGADISPLAYS];

typedef enum
{
	CMODE_NORMAL,
	CMODE_DUALPF,
	CMODE_EXTRAHB,
	CMODE_HAM,
	CMODE_EXTRAHB_ECS_KILLEHB
} CMODE_T;

static void select_lts(void);

static uae_u32 ham_lastcolor;

int debug_bpl_mask = 0xff, debug_bpl_mask_one;

/* mirror of chipset_mask */
bool ecs_agnus;
bool ecs_denise, ecs_denise_only;
bool aga_mode;
bool agnusa1000;
bool denisea1000_noehb;
bool denisea1000;

bool direct_rgb;

static int linedbl;

int interlace_seen;
int detected_screen_resolution;

#define AUTO_LORES_FRAMES 10
static int can_use_lores = 0, frame_res, frame_res_lace;
static int resolution_count[RES_MAX + 1], lines_count;
static int center_reset;
static bool init_genlock_data;
bool need_genlock_data;
int video_recording_active;

/* Lookup tables for dual playfields.  The dblpf_*1 versions are for the case
that playfield 1 has the priority, dbplpf_*2 are used if playfield 2 has
priority.  If we need an array for non-dual playfield mode, it has no number.  */
/* The dbplpf_ms? arrays contain a shift value.  plf_spritemask is initialized
to contain two 16 bit words, with the appropriate mask if pf1 is in the
foreground being at bit offset 0, the one used if pf2 is in front being at
offset 16.  */

static int dblpf_ms1[256], dblpf_ms2[256], dblpf_ms[256];
static int dblpf_ind1[256], dblpf_ind2[256];

static const int dblpfofs[] = { 0, 2, 4, 8, 16, 32, 64, 128 };

static int sprite_offs[256];

/* Video buffer description structure. Filled in by the graphics system
* dependent code. */

/* OCS/ECS color lookup table. */
xcolnr xcolors[4096];

static int chunky_out_prev_len;
static uae_u32 chunky_out[4096], dpf_chunky_out[4096];

#ifdef AGA
/* AGA mode color lookup tables */
unsigned int xredcolors[256], xgreencolors[256], xbluecolors[256];
static int dblpf_ind1_aga[256], dblpf_ind2_aga[256];
static uae_u8 dblpf_index_aga[2][8][256];
#else
static int dblpf_ind1_aga[1], dblpf_ind2_aga[1];
static uae_u8 dblpf_index_aga[2][8][1];
#endif
int xredcolor_s, xredcolor_b, xredcolor_m;
int xgreencolor_s, xgreencolor_b, xgreencolor_m;
int xbluecolor_s, xbluecolor_b, xbluecolor_m;

xcolnr fullblack;
static struct color_entry direct_colors_for_drawing_bypass;

static xcolnr *p_acolors;
static xcolnr *p_xcolors;

static uae_u8 *refresh_indicator_buffer;
static uae_u8 *refresh_indicator_changed, *refresh_indicator_changed_prev;
static int refresh_indicator_height;

static int center_horizontal_offset;
/* The visible window: VISIBLE_LEFT_BORDER contains the left border of the visible
area, VISIBLE_RIGHT_BORDER the right border.  These are in window coordinates.  */
int visible_left_border, visible_right_border;
/* Pixels outside of visible_start and visible_stop are always black */
static int visible_left_start, visible_right_stop;
static int visible_top_start, visible_bottom_stop;
static bool exthblanken;
static int exthblank;
static bool syncdebug;

static int linetoscr_x_adjust;
static int thisframe_y_adjust, thisframe_y_adjust_real, prev_thisframe_y_adjust_real;
static bool center_y_erase, erase_next_draw;
static int min_ypos_for_screen;
static int max_ypos_thisframe1;
static int thisframe_first_drawn_line, thisframe_last_drawn_line;

/* A frame counter that forces a redraw after at least one skipped frame in
interlace mode.  */
static int last_redraw_point;

#define MAX_STOP 30000

/* These are generated by the drawing code from the line_decisions array for
each line that needs to be drawn.  These are basically extracted out of
bit fields in the hardware registers.  */
static int bplmode, bplmode_new;
static bool bplehb_eke, bplham, bplehb, bpldualpf, bpldualpfpri;
static uae_u8 bplehb_mask;
static int bplbypass, bplcolorburst, bplcolorburst_field;
static int plf1pri, plf2pri, bpland;
static uae_u32 plf_sprite_mask;
static int sbasecol[2], sbasecol2[2];
static bool ecs_genlock_features_active;
static uae_u8 ecs_genlock_features_mask;
static bool ecs_genlock_features_colorkey;
static bool aga_genlock_features_zdclken;
static int doublescan2xx;

uae_sem_t gui_sem;

static std::atomic<int> rga_denise_fast_read{0}, rga_denise_fast_write{0};
#define DENISE_RGA_SLOT_FAST_TOTAL 1024
static struct denise_rga rga_denise_fast[DENISE_RGA_SLOT_FAST_TOTAL];

typedef void (*LINETOSRC_FUNC)(void);
static LINETOSRC_FUNC lts;
static bool lts_changed, lts_request;
typedef void (*LINETOSRC_FUNCF)(int,int,int,int,int,int,int,int,uae_u32,uae_u8**,uae_u8**,int,int*,int,struct linestate*);
static int lts_hres_shift;

static int denise_hcounter, denise_hcounter_next, denise_hcounter_new, denise_hcounter_prev, denise_hcounter_cmp;
static bool denise_accurate_mode;
static uae_u32 bplxdat[MAX_PLANES], bplxdat2[MAX_PLANES], bplxdat3[MAX_PLANES];
static uae_u64 bplxdat_64[MAX_PLANES], bplxdat2_64[MAX_PLANES], bplxdat3_64[MAX_PLANES];
static uae_u16 bplcon0_denise, bplcon1_denise, bplcon2_denise, bplcon3_denise, bplcon4_denise;
static uae_u8 bplcon4_denise_xor_val, bplcon4_denise_sbase, bplcon4_denise_xor_val2;
static int bplcon1_shift[2], bplcon1_shift_full[2], bplcon1_shift_full_masked[2], bplshiftcnt[2];
static int bplcon1_shift_mask, bplcon1_shift_mask_full;
static int denise_res, denise_res_size;
static bool denise_ecsshres;
static uae_u16 denise_diwstrt, denise_diwstop;
static int denise_hstrt, denise_hstop, denise_diwhigh, denise_diwhigh2;
static int denise_brdstrt, denise_brdstop;
static int denise_brdstrt_lores, denise_brdstop_lores;
static bool denise_brdstrt_unalign, denise_brdstop_unalign;
static int denise_hstrt_lores, denise_hstop_lores;
static bool denise_hstrt_unalign, denise_hstop_unalign, denise_phbstrt_unalign, denise_phbstop_unalign;
static int denise_hbstrt_lores, denise_hbstop_lores;
static int denise_strlong_lores, denise_strlong_hd;
static bool denise_strlong_unalign, strlong_emulation;
static int denise_phbstrt, denise_phbstop, denise_phbstrt_lores, denise_phbstop_lores;
static int linear_denise_vbstrt, linear_denise_vbstop;
static int linear_denise_frame_hbstrt, linear_denise_frame_hbstop;
static int linear_denise_frame_hbstrt_total, linear_denise_frame_hbstop_total;
static int linear_denise_frame_hbstop_min;
static int linear_denise_frame_hbstrt_sel, linear_denise_frame_hbstop_sel;
static bool denise_blanking_changed;
static int linear_denise_strobe_offset;
static int denise_strobe_offset;
static int denise_visible_lines, denise_visible_lines_counted;
static uae_u16 hbstrt_denise_reg, hbstop_denise_reg;
static uae_u16 fmode_denise, denise_bplfmode, denise_sprfmode;
static bool denise_bplfmode64, denise_sprfmode64;
static int bpldat_fmode;
static int fetchmode_size_denise, fetchmode_mask_denise;
static int delayed_vblank_ecs, delayed_pvblank_aga;
static bool denise_hdiw, denise_hblank, denise_phblank, denise_vblank, denise_pvblank;
static bool denise_vblank_ocs_prev;
static bool diw_disable;
static bool denise_blank_active, denise_blank_active2, denise_hblank_active, denise_vblank_active;
static bool debug_special_csync, debug_special_hvsync;
static bool exthblankon_ecs, exthblankon_ecsonly, exthblankon_aga;
static bool denise_csync, denise_vsync, denise_hsync, denise_blank_enabled;
static bool denise_csync_blanken, denise_csync_blanken2;
static bool diwhigh_written;
struct color_entry denise_colors;
static bool bpl1dat_trigger, bpl1dat_copy;
static uae_u32 bordercolor, bordercolor_ecs_shres;
static int sprites_hidden, sprites_hidden2, sprite_hidden_mask;
static uae_u32 sprite_pixdata;
static bool bordersprite, borderblank, bordertrans;
static bool bpldat_copy[2];
static int denise_planes, denise_max_planes;
static bool denise_odd_even, denise_max_odd_even;
static int pix_prev;
static int last_bpl_pix;
static int previous_strobe;
static bool denise_strlong, denise_strlong_fast, agnus_lol, extblank;
static int lol, lol_fast;
static int denise_lol_shift_prev;
static bool denise_lol_shift_enable;
static int decode_specials, decode_specials_debug;
static int *dpf_lookup;
static const uae_u8 *dpf_lookup_aga;
static int denise_sprres, denise_spr_add, denise_spr_shiftsize;
static int denise_xposmask, denise_xposmask_mask_lores;
static uae_u16 clxcon, clxcon2;
static int clxcon_bpl_enable_o, clxcon_bpl_match_o;
static int clxcon_bpl_enable, clxcon_bpl_match;
static uae_u16 clxcon_bpl_enable_55, clxcon_bpl_enable_aa;
static uae_u16 clxcon_bpl_match_55, clxcon_bpl_match_aa;
static int aga_delayed_color_idx;
static uae_u16 aga_delayed_color_val, aga_delayed_color_con2, aga_delayed_color_con3;
static int aga_unalign0, aga_unalign1, bpl1dat_unalign, reswitch_unalign;
static uae_u16 delayed_fmode;
#if 0
static int bplcon0_res_unalign, bplcon0_res_unalign_res;
#endif
static uae_u8 loaded_pix, loaded_pixs[4];
static int hresolution, hresolution_inv, hresolution_add;
static bool denise_sprite_blank_active;
static int delayed_sprite_vblank_ecs;
static bool denise_burst;
static int *debug_dma_dhpos_odd;
static struct dma_rec *debug_dma_ptr;
static int denise_cycle_half;
static int denise_vblank_extra_top[2], denise_vblank_extra_bottom[2];
static int denise_hblank_extra_left[2], denise_hblank_extra_right[2];
static uae_u32 dtbuf[2][4];
static uae_u8 dtgbuf[2][4];

struct denise_spr
{
	int num;
	uae_u16 pos, ctl;
	uae_u16 dataa, datab;
	uae_u64 dataa64, datab64;
	uae_u64 dataa64_delayed, datab64_delayed;
	int xpos, xpos_lores;
	int armed; // One-based slot in dprspt, or zero when disarmed.
	int armeds;
	uae_u16 dataas, databs;
	uae_u64 dataas64, databs64;
	bool attached;
	bool shiftercopydone;
	int shift;
	int pix;
};
static struct denise_spr dspr[MAX_SPRITES];
static struct denise_spr *dprspt[MAX_SPRITES + 1], *dprspts[MAX_SPRITES + 1];
static constexpr uae_u16 SPRITE_XPOS_ARMED = 0x8000;
static_assert(MAX_SPRITES == 8);
static uae_u16 dprspt_xpos[MAX_SPRITES]; // Same order as dprspt; unused lanes are zero.
static int denise_spr_nr_armed, denise_spr_nr_armeds;
static bool denise_spr_may_have_zero_phase;
static int sprite_lts_selected;
static uae_u16 bplcoltable[256];
static uae_u16 sprcoltable[256];
static uae_u16 sprbplcoltable[256];
static uae_u8 sprcolmask;
static int denise_spr_nearestcnt;

static int denise_y_start, denise_y_end;

static int denise_pixtotal, denise_pixtotalv, denise_linecnt, denise_startpos, denise_cck, denise_endcycle;
static int denise_pixtotalskip_start, denise_pixtotalskip_end, denise_hdelay;
static int denise_pixtotal_max, denise_pixtotal_totalmax;
static uae_u32 *denise_pixtotal_max_buf_1x, *denise_pixtotal_max_buf_2x, *denise_pixtotal_max_buf_4x;
static uae_u32 *buf1, *buf2, *buf_d;
static uae_u8 *gbuf;
static uae_u8 pixx0, pixx1, pixx2, pixx3;
static uae_u32 debug_buf[256 * 2 * 4], debug_bufx[256 * 2 * 4];
static int hbstrt_offset, hbstop_offset;
static int denise_hsync_offset;
static int denise_hbstrt_relative_cnt;
static int hstrt_offset, hstop_offset;
static int bpl1dat_trigger_offset;
static int internal_pixel_cnt, internal_pixel_start_cnt;
static int frame_internal_pixel_cnt;
static int frame_internal_pixel_start_cnt, denise_line_xshift;
static bool no_denise_lol, denise_strlong_seen;
#define STRLONG_SEEN_DELAY 2
static int denise_strlong_seen_delay;
static bool denise_vsync_bpl_detect;
static int linear_vb_offset;
static int denise_afterreset;

void set_inhibit_frame(int monid, int bit)
{
	struct amigadisplay *ad = &adisplays[monid];
	ad->inhibit_frame |= 1 << bit;
}
void clear_inhibit_frame(int monid, int bit)
{
	struct amigadisplay *ad = &adisplays[monid];
	ad->inhibit_frame &= ~(1 << bit);
}
void toggle_inhibit_frame(int monid, int bit)
{
	struct amigadisplay *ad = &adisplays[monid];
	ad->inhibit_frame ^= 1 << bit;
}

void denise_set_hdiw(bool hdiw)
{
	denise_hdiw = hdiw;
}
bool denise_get_hdiw(void)
{
	return denise_hdiw;
}

static void clearbuffer(struct vidbuffer *dst)
{
	if (!dst->bufmem_allocated)
		return;
	uae_u8 *p = dst->bufmem_allocated;
	for (int y = 0; y < dst->height_allocated; y++) {
		memset(p, 0, dst->width_allocated * dst->pixbytes);
		p += dst->rowbytes;
	}
}

static void count_frame(int monid)
{
	struct amigadisplay *ad = &adisplays[monid];
	ad->framecnt++;
	if (ad->framecnt >= currprefs.gfx_framerate || currprefs.monitoremu) {
		ad->framecnt = 0;
	}
	if (ad->inhibit_frame) {
		ad->framecnt = 1;
	}
}

STATIC_INLINE int xshift(int x, int shift)
{
	if (shift < 0)
		return x >> (-shift);
	else
		return x << shift;
}

int coord_native_to_amiga_x(int x)
{
	int x1 = (denise_hdelay << (RES_MAX + 1)) / 2;
	int x2 = internal_pixel_start_cnt >> (doublescan ? 2 : 1);
	x += x1;
	x += x2;
	return x;
}

int coord_native_to_amiga_y(int y)
{
	y += (minfirstline_linear + LINES_AFTER_VSYNC) << linedbl;
	y >>= linedbl;
	return y;
}

#ifdef AMIBERRY
// Native buffer rows per display line, as a shift; the scale applied by
// coord_native_to_amiga_y().
int coord_native_line_shift(void)
{
	return linedbl;
}
#endif

void notice_screen_contents_lost(int monid)
{
	struct amigadisplay *ad = &adisplays[monid];
	ad->picasso_redraw_necessary = 1;
	ad->frame_redraw_necessary = 2;
}

bool isnativevidbuf(int monid)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	if (vidinfo->outbuffer == NULL)
		return false;
	if (vidinfo->outbuffer == vidinfo->inbuffer)
		return true;
	return !vidinfo->outbuffer->hardwiredpositioning;
}

struct blank_span {
	int first;
	int end;
};

enum blank_edge {
	blank_ham_left, blank_tv_left, blank_tv_right, blank_edge_count
};

struct blankline_state {
	blank_span edges[blank_edge_count];
	bool whole;
};

// calculate_linetype() can map each chipset line to two output rows.
static constexpr int MAX_BLANK_ROWS = MAXVPOS_LINES_ECS * 2;
// Keep the spans with the raw raster: an adapter can decode the other
// interlace field again before Denise replaces those rows.
static blankline_state blanklines[MAX_BLANK_ROWS];
static int blankline_row_count;

static bool denise_defer_blanks(void)
{
#ifdef WITH_SPECIALMONITORS
	return currprefs.monitoremu && currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA;
#else
	return false;
#endif
}

static void denise_clear_blanks(void)
{
	std::fill_n(blanklines, blankline_row_count, blankline_state{});
	blankline_row_count = 0;
}

static bool vertical_changed, horizontal_changed;
extern int plffirstline_total, plflastline_total;
extern int diwfirstword_total, diwlastword_total;
extern int ddffirstword_total, ddflastword_total;
extern int firstword_bplcon1;
extern bool lof_display;

#define MIN_DISPLAY_W 256
#define MIN_DISPLAY_H 192
#define MAX_DISPLAY_W 362
#define MAX_DISPLAY_H 283

static int gclow, gcloh, gclox, gcloy, gclorealh;
static int stored_left_start, stored_top_start, stored_width, stored_height;
static int horizontal_compatibility_offset;

#ifdef AMIBERRY
static bool autoscale_sprite_left_edge;
static bool autoscale_sprite_right_edge;
static int autoscale_sprite_zero_firstword = 30000;
static int autoscale_sprite_zero_lastword;
// Columns (internal_pixel_cnt) that showed picture data this frame: fetched
// bitplane words and sprites 1-7. Inside a display window wider than the
// fetch, the remaining columns show only COLOR00 and sprite 0 (the pointer).
static int autoscale_picture_firstpixel = 30000;
static int autoscale_picture_lastpixel;
// Interior sprite positions cannot change horizontal bounds or edge flags.
static int autoscale_sprite_cached_firstpixel = 1;
static int autoscale_sprite_cached_lastpixel;

static void track_autoscale_picture_span(const int start, const int end)
{
	if (start < autoscale_picture_firstpixel) {
		autoscale_picture_firstpixel = start;
	}
	if (end > autoscale_picture_lastpixel) {
		autoscale_picture_lastpixel = end;
	}
}
#endif

static void update_diwfirstword_total(const int firstword)
{
#ifdef AMIBERRY
	if (firstword <= diwfirstword_total) {
		autoscale_sprite_left_edge = false;
	}
#endif
	if (firstword < diwfirstword_total) {
		diwfirstword_total = firstword;
	}
}

static void update_diwlastword_total(const int lastword)
{
#ifdef AMIBERRY
	if (lastword >= diwlastword_total) {
		autoscale_sprite_right_edge = false;
	}
#endif
	if (lastword > diwlastword_total) {
		diwlastword_total = lastword;
	}
}

#ifdef AMIBERRY
int get_autoscale_sprite_horizontal_edges(void)
{
	int edges = 0;
	if (autoscale_sprite_left_edge) {
		edges |= AUTOSCALE_SPRITE_EDGE_LEFT;
	}
	if (autoscale_sprite_right_edge) {
		edges |= AUTOSCALE_SPRITE_EDGE_RIGHT;
	}
	return edges;
}

static void get_autoscale_horizontal_limits(const int firstword, const int lastword,
	int* left, int* right)
{
	const int skip = denise_hdelay << (RES_MAX + 1);
	int diwfirst = firstword + skip;
	int diwlast = lastword + skip;
	if (!firstword || !lastword) {
		diwfirst = ddffirstword_total << (RES_MAX + 1);
		diwlast = ddflastword_total << (RES_MAX + 1);
	}

	if (doublescan <= 0 && !programmedmode
		&& currprefs.gfx_overscanmode < OVERSCANMODE_EXTREME) {
		const int min = 92 << RES_MAX;
		const int max = 460 << RES_MAX;
		diwfirst = std::max(diwfirst, min);
		diwlast = std::min(diwlast, max);
	}

	int x = diwfirst - (hdisplay_left_border << (RES_MAX + 1)) + (1 << RES_MAX);
	const int width = (diwlast - diwfirst) >> hresolution_inv;
	x >>= hresolution_inv;
	x = std::max(x, 0);
	*left = x;
	*right = x + width;
}

int get_autoscale_sprite_zero_horizontal_edges(int* left, int* right)
{
	if (!left || !right) {
		return 0;
	}

	int source_left;
	int source_right;
	get_autoscale_horizontal_limits(diwfirstword_total, diwlastword_total,
		&source_left, &source_right);
	get_autoscale_horizontal_limits(
		std::min(diwfirstword_total, autoscale_sprite_zero_firstword),
		std::max(diwlastword_total, autoscale_sprite_zero_lastword), left, right);

	int edges = 0;
	if (*left < source_left) {
		edges |= AUTOSCALE_SPRITE_EDGE_LEFT;
	}
	if (*right > source_right) {
		edges |= AUTOSCALE_SPRITE_EDGE_RIGHT;
	}
	return edges;
}

bool get_autoscale_picture_horizontal_limits(int* left, int* right)
{
	if (!left || !right || autoscale_picture_lastpixel <= autoscale_picture_firstpixel) {
		return false;
	}
	get_autoscale_horizontal_limits(autoscale_picture_firstpixel,
		autoscale_picture_lastpixel, left, right);
	return *right > *left;
}

void reset_autoscale_sprite_horizontal_edges(void)
{
	autoscale_sprite_left_edge = false;
	autoscale_sprite_right_edge = false;
	autoscale_sprite_zero_firstword = 30000;
	autoscale_sprite_zero_lastword = 0;
}

void reset_autoscale_picture_horizontal_limits(void)
{
	autoscale_picture_firstpixel = 30000;
	autoscale_picture_lastpixel = 0;
	autoscale_sprite_cached_firstpixel = 1;
	autoscale_sprite_cached_lastpixel = 0;
}
#endif

void get_filter_compatibility_offset(int *dx, int *dy, bool mode)
{
	int x = 0, y = 0;
	// backwards compatibility offset
	if (mode) {
		x -= horizontal_compatibility_offset << hresolution;
	}
	if (!ecs_denise) {
		x -= 1 << hresolution;
		if (ecs_agnus || agnusa1000) {
			y += 1 << currprefs.gfx_vresolution;
		}
	}
	if (currprefs.gfx_overscanmode >= OVERSCANMODE_BROADCAST) {
		x += 1 << (hresolution + 1);
	}
	*dx = x;
	*dy = y;
}

void get_custom_topedge(int *xp, int *yp, bool max)
{
	if (isnativevidbuf(0) && !max) {
		int x = visible_left_border;
		int y = minfirstline << currprefs.gfx_vresolution;

		int dx = 0, dy = 0;
		get_filter_compatibility_offset(&dx, &dy, true);
		x += dx;
		y += dy;

		x += (0x38 / 4) << hresolution;

		*xp = x;
		*yp = y;
	} else {
		*xp = 0;
		*yp = 0;
	}
}

static void reset_custom_limits(void)
{
	gclow = gcloh = gclox = gcloy = 0;
	gclorealh = -1;
	center_reset = 1;
}

int get_vertical_visible_height(bool useoldsize)
{
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;
	int h = vidinfo->inbuffer->inheight;

	if (programmedmode <= 1) {
		h = maxvsize_display;
		if (useoldsize) {
			// 288/576 or 243/486
			if (h == 288 || h == 243) {
				h--;
			}
		}
		if (currprefs.gfx_overscanmode >= OVERSCANMODE_BROADCAST) {
			h += 2;
		}
		h <<= currprefs.gfx_vresolution;
		if (h > vidinfo->inbuffer->inheight) {
			h = vidinfo->inbuffer->inheight;
		}
	}
	if (interlace_seen && currprefs.gfx_vresolution > 0) {
		h -= 1 << (currprefs.gfx_vresolution - 1);
	}
	if (!syncdebug) {
		bool hardwired = true;
		if (ecs_agnus) {
			hardwired = (new_beamcon0 & BEAMCON0_VARVBEN) == 0;
		}
		if (hardwired) {
			int hh = denise_visible_lines_counted;
			if (currprefs.gfx_overscanmode >= OVERSCANMODE_BROADCAST) {
				hh += 2;
			}
			hh <<= currprefs.gfx_vresolution;
			if (h > hh) {
				h = hh;
			}
		}
	}
	return h;
}

void get_custom_raw_limits(int *pw, int *ph, int *pdx, int *pdy)
{
	if (stored_width > 0) {
		*pw = stored_width;
		*ph = stored_height;
		*pdx = stored_left_start;
		*pdy = stored_top_start;
	} else {
		int x = visible_left_border;
		x = std::max(x, visible_left_start);
		*pdx = x;
		int x2 = visible_right_border;
		x2 = std::min(x2, visible_right_stop);
		*pw = x2 - x;
		int y = min_ypos_for_screen;
		y = std::max(y, visible_top_start);
		*pdy = y;
		int y2 = max_ypos_thisframe1;
		y2 = std::min(y2, visible_bottom_stop);
		*ph = y2 - y;
	}
}

struct tv_overscan_insets {
	int x, y;
};

static tv_overscan_insets get_tv_overscan_insets(void)
{
	const int steps = OVERSCANMODE_OVERSCAN - currprefs.gfx_overscanmode;
	if (steps <= 0) {
		return {};
	}
	const int lores_x = steps * 8 - (currprefs.gfx_overscanmode == 0 ? 6 : 0);
	return { lores_x << hresolution, (steps * 5) << currprefs.gfx_vresolution };
}

void check_custom_limits(void)
{
	struct amigadisplay *ad = &adisplays[0];
	struct gfx_filterdata *fd = &currprefs.gf[ad->gf_index];

	int left = fd->gfx_filter_left_border < 0 ? 0 : fd->gfx_filter_left_border >> (RES_MAX - currprefs.gfx_resolution);
	int right = fd->gfx_filter_right_border < 0 ? 0 : fd->gfx_filter_right_border >> (RES_MAX - currprefs.gfx_resolution);
	int top = fd->gfx_filter_top_border < 0 ? 0 : fd->gfx_filter_top_border;
	int bottom = fd->gfx_filter_bottom_border < 0 ? 0 : fd->gfx_filter_bottom_border;

	denise_vblank_extra_top[0] = -1;
	denise_vblank_extra_bottom[0] = 30000;
	denise_hblank_extra_left[0] = -1;
	denise_hblank_extra_right[0] = 30000;
	denise_vblank_extra_top[1] = -1;
	denise_vblank_extra_bottom[1] = 30000;
	denise_hblank_extra_left[1] = -1;
	denise_hblank_extra_right[1] = 30000;

	if (left > 0) {
		left += (0x38 * 4) >> (RES_MAX - currprefs.gfx_resolution);
	}
	if (right > 0) {
		right += (0x38 * 4) >> (RES_MAX - currprefs.gfx_resolution);
	}

	int vshift = currprefs.gfx_vresolution;
	if (doublescan == 1 && vshift > 0) {
		vshift--;
	}

	const bool open_x = visible_left_start == 0 && visible_right_stop == MAX_STOP;
	const bool open_y = visible_top_start == 0 && visible_bottom_stop == MAX_STOP;
	denise_vblank_extra_top[0] = visible_top_start >> vshift;
	denise_vblank_extra_bottom[0] = visible_bottom_stop >> vshift;
	denise_hblank_extra_left[0] = visible_left_start;
	denise_hblank_extra_right[0] = visible_right_stop;

	if (left > visible_left_start) {
		visible_left_start = left;
		denise_hblank_extra_left[1] = visible_left_start;
	}
	if (right > left && right < visible_right_stop) {
		visible_right_stop = right;
		denise_hblank_extra_right[1] = visible_right_stop;
	}

	if (top > visible_top_start) {
		visible_top_start = top;
		denise_vblank_extra_top[1] = visible_top_start >> vshift;
	}
	if (bottom > top && bottom < visible_bottom_stop) {
		visible_bottom_stop = bottom;
		denise_vblank_extra_bottom[1] = visible_bottom_stop >> vshift;
	}

	if (currprefs.gfx_overscanmode < OVERSCANMODE_OVERSCAN || fd->gfx_filter_blanking > 0) {
		denise_vblank_extra_top[1] = denise_vblank_extra_top[0];
		denise_vblank_extra_bottom[1] = denise_vblank_extra_bottom[0];
		denise_hblank_extra_left[1] = denise_hblank_extra_left[0];
		denise_hblank_extra_right[1] = denise_hblank_extra_right[0];
	}

	// An adapter needs open drawing limits. Apply TV insets to its presented
	// frame without changing the limits used by the renderer or autoscale.
	if (denise_defer_blanks() && currprefs.gfx_overscanmode < OVERSCANMODE_OVERSCAN) {
		const auto tv = get_tv_overscan_insets();
		if (open_x && visible_right_border > visible_left_border) {
			const int inset = std::min(tv.x, (visible_right_border - visible_left_border - 1) / 2);
			denise_hblank_extra_left[1] = visible_left_border + inset;
			denise_hblank_extra_right[1] = visible_right_border - inset;
		}
		if (open_y && linear_vpos_vb_start > linear_vpos_vb_end) {
			// Compare in linear beam lines, not output rows. Interlaced and
			// line-doubled rows are selected later by calculate_linetype().
			const int row_shift = doublescan > 0 && interlace_seen <= 0
				? std::max(currprefs.gfx_vresolution - 1, 0) : currprefs.gfx_vresolution;
			const int inset = std::min(tv.y >> row_shift, (linear_vpos_vb_start - linear_vpos_vb_end - 1) / 2);
			denise_vblank_extra_top[1] = linear_vpos_vb_end + inset;
			denise_vblank_extra_bottom[1] = linear_vpos_vb_start - inset;
		}
	}

	//write_log("%d %d %d %d\n", denise_vblank_extra_top, denise_vblank_extra_bottom, visible_top_start, visible_bottom_stop);
}

void set_custom_limits (int w, int h, int dx, int dy)
{
	struct amigadisplay *ad = &adisplays[0];
	struct gfx_filterdata *fd = &currprefs.gf[ad->gf_index];
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;
	struct vidbuffer *vb = vidinfo->inbuffer;

	if (dx > 0 && w > 0) {
		dx -= 1 << currprefs.gfx_resolution;
	}

	if (fd->gfx_filter_left_border == 0) {
		w = 0;
		dx = 0;
	}
	if (fd->gfx_filter_top_border == 0) {
		h = 0;
		dy = 0;
	}
#ifdef WITH_SPECIALMONITORS
	if (specialmonitor_uses_control_lines() || (fd->gfx_filter_blanking <= 0 && currprefs.gfx_overscanmode >= OVERSCANMODE_OVERSCAN)) {
		w = -1;
		h = -1;
	}
#endif

	const auto tv = get_tv_overscan_insets();

	int vshift = currprefs.gfx_vresolution;
	if (doublescan == 1) {
		vshift--;
	}
	if (vshift < 0) {
		vshift = 0;
	}

	if (w <= 0 || dx < 0) {
		visible_left_start = 0;
		visible_right_stop = MAX_STOP;
	} else {
		if (dx < tv.x) {
			w -= 2 * (tv.x - dx);
			dx = tv.x;
		}
		visible_left_start = visible_left_border + dx;
		visible_right_stop = visible_left_start + w;
		if (dx <= 0 && currprefs.gfx_overscanmode >= OVERSCANMODE_BROADCAST) {
			visible_right_stop += 2 << currprefs.gfx_resolution;
		}
	}

	if (h <= 0 || dy < 0) {
		visible_top_start = 0;
		visible_bottom_stop = MAX_STOP;
	} else {
		int startypos = linear_vpos_vb_end << vshift;
		visible_top_start = startypos + dy;
		visible_bottom_stop = startypos + dy + h;
		visible_top_start += tv.y;
		visible_bottom_stop -= tv.y;
	}

	check_custom_limits();
}

void store_custom_limits(int w, int h, int x, int y)
{
	stored_left_start = x;
	stored_top_start = y;
	stored_width = w;
	stored_height = h;
#if 0
	write_log (_T("%dx%d %dx%d %dx%d %dx%d %d\n"), x, y, w, h,
	   	currprefs.gfx_xcenter_pos,
		currprefs.gfx_ycenter_pos,
		currprefs.gfx_xcenter_size,
		currprefs.gfx_ycenter_size,
		currprefs.gfx_filter_autoscale);
#endif
}

#ifdef AMIBERRY
bool custom_limits_are_provisional(void)
{
	return plffirstline_total >= 30000;
}
#endif

int get_custom_limits(int *pw, int *ph, int *pdx, int *pdy, int *prealh, int *hres, int *vres)
{
	static int interlace_count;
	static int interlace_lof[2];
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;
	int w, h, dx, dy, y1, y2, dbl1, dbl2;
	int ret = 0;

	if (!pw || !ph || !pdx || !pdy) {
		reset_custom_limits();
		return 0;
	}

	*hres = hresolution;
	*vres = currprefs.gfx_vresolution;

	if (!isnativevidbuf(0)) {
		*pw = vidinfo->inbuffer->outwidth;
		*ph = vidinfo->inbuffer->outheight;
		*pdx = 0;
		*pdy = 0;
		*prealh = -1;
		return 1;
	}

	*pw = gclow;
	*ph = gcloh;
	*pdx = gclox;
	*pdy = gcloy;
	*prealh = gclorealh;

	if (gclow > 0 && gcloh > 0)
		ret = -1;

	if (interlace_seen) {
		for (;;) {
			if (!currprefs.gfx_iscanlines) {
				// if more than 1 long or short frames only: accept it, we may have double (non field) mode.
				if (interlace_lof[0] >= 2 || interlace_lof[1] >= 2) {
					break;
				}
			}
			// wait for long frame
			if (interlace_lof[0] && interlace_lof[1]) {
				if (!lof_display) {
					return ret;
				}
				break;
			}
			interlace_lof[lof_display]++;
			return ret;
		}
	} else {
		interlace_count = 0;
		interlace_lof[0] = 0;
		interlace_lof[1] = 0;
	}

	int skip = denise_hdelay << (RES_MAX + 1);
	int diwfirst = diwfirstword_total + skip;
	int diwlast = diwlastword_total + skip;

	int ddffirst = ddffirstword_total << (RES_MAX + 1);
	int ddflast = ddflastword_total << (RES_MAX + 1);

	// if HDIW end or start is missing
	if (!diwfirstword_total || !diwlastword_total) {
		diwfirst = ddffirst;
		diwlast = ddflast;
	}

	if (doublescan <= 0 && !programmedmode && currprefs.gfx_overscanmode < OVERSCANMODE_EXTREME) {
		int min = 92 << RES_MAX;
		int max = 460 << RES_MAX;
		if (diwfirst < min)
			diwfirst = min;
		if (diwlast > max)
			diwlast = max;
		if (ddffirstword_total < 30000) {
			if (ddffirst < min)
				ddffirst = min;
			if (ddflast > max)
				ddflast = max;
			if (0 && !aga_mode) {
				if (ddffirst > diwfirst)
					diwfirst = ddffirst;
				if (ddflast < diwlast)
					diwlast = ddflast;
			}
		}
	}

	w = diwlast - diwfirst;
	dx = diwfirst - (hdisplay_left_border << (RES_MAX + 1)) + (1 << RES_MAX);

	w >>= hresolution_inv;
	dx >>= hresolution_inv;

	y2 = plflastline_total;
	y1 = plffirstline_total;
	if (exthblankon_ecs) {
		y1--;
	}

	if (minfirstline_linear > y1) {
		y1 = minfirstline_linear;
	}

	dbl2 = dbl1 = currprefs.gfx_vresolution;
	if (doublescan > 0 && interlace_seen <= 0) {
		dbl1--;
		dbl2--;
	}

	h = y2 - y1 + 1;
	dy = y1 - minfirstline_linear;

	if (plffirstline_total >= 30000) {
		// no planes enabled during frame
		if (ret < 0)
			return 1;
		h = currprefs.ntscmode ? 200 : 240;
		w = 320 << hresolution;
		dy = 36 / 2;
		dx = 58;
	}

	if (dx < 0) {
		dx = 0;
	}
	if (dy < 0) {
		dy = 0;
	}

	*prealh = -1;
	if (programmedmode != 1 && plffirstline_total < 30000) {
		int th = (current_linear_vpos - minfirstline_linear) * 95 / 100;
		if (th > h) {
			th = xshift(th, dbl1);
			*prealh = th;
		}
	}

	dy = xshift(dy, dbl2);
	h = xshift(h, dbl1);

	if (w == 0 || h == 0)
		return 0;

#if 0
	if (doublescan <= 0 && programmedmode != 1) {
		if ((w >> currprefs.gfx_resolution) < MIN_DISPLAY_W) {
			dx += (w - (MIN_DISPLAY_W << currprefs.gfx_resolution)) / 2;
			w = MIN_DISPLAY_W << currprefs.gfx_resolution;
		}
		if ((w >> currprefs.gfx_resolution) > MAX_DISPLAY_W) {
			dx += (w - (MAX_DISPLAY_W << currprefs.gfx_resolution)) / 2;
			w = MAX_DISPLAY_W << currprefs.gfx_resolution;
		}
		if (currprefs.gfx_overscanmode < OVERSCANMODE_EXTREME) {
			if ((h >> dbl1) < MIN_DISPLAY_H) {
				dy += (h - (MIN_DISPLAY_H << dbl1)) / 2;
				h = MIN_DISPLAY_H << dbl1;
			}
			if ((h >> dbl1) > MAX_DISPLAY_H) {
				dy += (h - (MAX_DISPLAY_H << dbl1)) / 2;
				h = MAX_DISPLAY_H << dbl1;
			}
		}
	}
#endif

	if (gclow == w && gcloh == h && gclox == dx && gcloy == dy)
		return ret;

	if (w <= 0 || h <= 0 || dx < 0 || dy < 0)
		return ret;
	if (doublescan <= 0 && programmedmode != 1) {
		if (dx >= vidinfo->inbuffer->inwidth)
			return ret;
		if (dy >= vidinfo->inbuffer->inheight)
			return ret;
	}

	gclow = w;
	gcloh = h;
	gclox = dx;
	gcloy = dy;
	gclorealh = *prealh;
	*pw = w;
	*ph = h;
	*pdx = dx;
	*pdy = dy;
#if DEBUG
	write_log(_T("Display Size: %dx%d Offset: %dx%d\n"), w, h, dx, dy);
	write_log(_T("First: %d Last: %d Min: %d\n"),
		plffirstline_total, plflastline_total,
		minfirstline);
#endif
	center_reset = 1;
	resetfulllinestate();
	return 1;
}

void get_custom_mouse_limits (int *pw, int *ph, int *pdx, int *pdy, int dbl)
{
	int skip = denise_hdelay << (RES_MAX + 1);
	int w = diwlastword_total - diwfirstword_total;
	int dx = diwfirstword_total - skip;

	int y2 = plflastline_total + 1;
	int y1 = plffirstline_total;
	if (minfirstline_linear > y1) {
		y1 = minfirstline_linear;
	}

	int h = y2 - y1;
	int dy = y1 - minfirstline_linear;

	if (*pw > 0) {
		w = *pw;
	}

	if (*ph > 0) {
		h = *ph;
	}

	//int delay1 = (firstword_bplcon1 & 0x0f) | ((firstword_bplcon1 & 0x0c00) >> 6);
	//int delay2 = ((firstword_bplcon1 >> 4) & 0x0f) | (((firstword_bplcon1 >> 4) & 0x0c00) >> 6);

	int dbl1 = currprefs.gfx_vresolution;
	int dbl2 = dbl1;
	if ((doublescan > 0 || interlace_seen > 0) && !dbl) {
		dbl1--;
		dbl2--;
	}
	if (interlace_seen > 0) {
		dbl2++;
	}
	if (interlace_seen <= 0 && dbl) {
		dbl2--;
	}

	h = xshift (h, dbl1);
	dy = xshift (dy, dbl2);

	if (w < 1) {
		w = 1;
	}
	if (h < 1) {
		h = 1;
	}
	if (dx < 0) {
		dx = 0;
	}
	if (dy < 0) {
		dy = 0;
	}

	*pw = w; *ph = h;
	*pdx = dx; *pdy = dy;
}

static bool get_genlock_very_rare_and_complex_case(uae_u8 v)
{
	if (ecs_genlock_features_colorkey) {
		if (currprefs.genlock_effects) {
			if (v < 64 && (currprefs.ecs_genlock_features_colorkey_mask[0] & (1LL << v))) {
				return false;
			}
			if (v >= 64 && v < 128 && (currprefs.ecs_genlock_features_colorkey_mask[1] & (1LL << (v - 64)))) {
				return false;
			}
			if (v >= 128 && v < 192 && (currprefs.ecs_genlock_features_colorkey_mask[2] & (1LL << (v - 128)))) {
				return false;
			}
			if (v >= 192 && (currprefs.ecs_genlock_features_colorkey_mask[3] & (1LL << (v - 192)))) {
				return false;
			}
		} else {
			// color key match?
			if (denise_colors.color_regs_genlock[v]) {
				return false;
			}
		}
	}
	// plane mask match?
	if (currprefs.genlock_effects) {
		if (v & currprefs.ecs_genlock_features_plane_mask)
			return false;
	} else {
		if (v & ecs_genlock_features_mask)
			return false;
	}
	return true;
}
// false = transparent
static bool get_genlock_transparency(uae_u8 v)
{
	if (!ecs_genlock_features_active) {
		if (v == 0)
			return false;
		return true;
	} else {
		return get_genlock_very_rare_and_complex_case(v);
	}
}
static bool get_genlock_transparency_fast(uae_u8 v)
{
	if (!ecs_genlock_features_active) {
		if (v == 0)
			return false;
		return true;
	} else {
		return get_genlock_very_rare_and_complex_case(v);
	}
}

static bool get_genlock_transparency_border(void)
{
	if (!ecs_genlock_features_active) {
		return false;
	} else {
		// border color with BRDNTRAN bit set = not transparent
		if (bplcon3_denise & 0x0010)
			return true;
		return get_genlock_very_rare_and_complex_case(0);
	}
}

static bool get_genlock_transparency_border_fast(uae_u16 bplcon3)
{
	if (!ecs_genlock_features_active) {
		return false;
	} else {
		// border color with BRDNTRAN bit set = not transparent
		if (bplcon3 & 0x0010)
			return true;
		return get_genlock_very_rare_and_complex_case(0);
	}
}


static inline void select_dpf_lookup_aga(void)
{
	// Keep the AGA mapping current in ECS too: reset/restore expands BPLCON2 first.
	dpf_lookup_aga = dblpf_index_aga[bpldualpfpri][(bplcon3_denise >> 10) & 7];
}

static void gen_pfield_tables(void)
{
	for (int i = 0; i < 256; i++) {
		int plane1 = ((i >> 0) & 1) | ((i >> 1) & 2) | ((i >> 2) & 4) | ((i >> 3) & 8);
		int plane2 = ((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4) | ((i >> 4) & 8);

#ifdef AGA
		dblpf_ind1_aga[i] = plane1 == 0 ? plane2 : plane1;
		dblpf_ind2_aga[i] = plane2 == 0 ? plane1 : plane2;
		for (int offset = 0; offset < 8; offset++) {
			int plane2_color = plane2 ? plane2 + dblpfofs[offset] : 0;
			dblpf_index_aga[0][offset][i] = (uae_u8)(plane1 ? plane1 : plane2_color);
			dblpf_index_aga[1][offset][i] = (uae_u8)(plane2 ? plane2_color : plane1);
		}
#endif

		dblpf_ms1[i] = plane1 == 0 ? (plane2 == 0 ? 16 : 8) : 0;
		dblpf_ms2[i] = plane2 == 0 ? (plane1 == 0 ? 16 : 0) : 8;
		dblpf_ms[i] = i == 0 ? 16 : 8;

		if (plane2 > 0)
			plane2 += 8;
		// use OCS/ECS unused plane bits 6 and 7 for 
		// dualplayfield BPLCON2 invalid value emulation.
		int plane1x = (i & 0x40) ? 0 : plane1;
		int plane2x = (i & 0x80) ? 0 : plane2;
		dblpf_ind1[i] = plane1 == 0 ? plane2x : plane1x;
		dblpf_ind2[i] = plane2 == 0 ? plane1x : plane2x;

		sprite_offs[i] = (i & 15) ? 0 : 2;
	}
	select_dpf_lookup_aga();
}

void init_row_map(void)
{
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;
	struct vidbuffer *vb = vidinfo->inbuffer;
	static uae_u8 *oldbufmem;
	static int oldheight_alloc, oldheight, oldpitch;
	static bool oldgenlock, oldburst;

	if (vb->height_allocated > max_uae_height) {
		write_log(_T("Resolution too high, aborting\n"));
		abort();
	}
	int linedbld = currprefs.gfx_vresolution;
	linedbl = linedbld;
	if (doublescan > 0 && interlace_seen > 0) {
		linedbl *= 2;
	}
	int maxl = (MAXVPOS + 1) << linedbld;
	max_drawn_amiga_line = -1;

	vidinfo->xchange = 1 << (RES_MAX - currprefs.gfx_resolution);
	vidinfo->ychange = linedbl ? 1 : 2;

	if (oldheight_alloc == vb->height_allocated &&
		oldheight == vb->outheight &&
		oldpitch == vb->rowbytes &&
		oldgenlock == init_genlock_data &&
		oldburst == (row_map_color_burst_buffer ? 1 : 0)) {
			return;
	}
	xfree(row_map_genlock_buffer);
	row_map_genlock_buffer = NULL;
	if (init_genlock_data) {
		row_map_genlock_buffer = xcalloc(uae_u8, vb->width_allocated * (vb->height_allocated + 2));
	}
	xfree(row_map_color_burst_buffer);
	row_map_color_burst_buffer = NULL;
	if (currprefs.cs_color_burst) {
		row_map_color_burst_buffer = xcalloc(uae_u8, vb->height_allocated + 2);
	}
	oldheight_alloc = vb->height_allocated;
	oldheight = vb->outheight;
	oldpitch = vb->rowbytes;
	oldgenlock = init_genlock_data;
	oldburst = row_map_color_burst_buffer ? 1 : 0;


	visible_left_start = 0;
	visible_right_stop = MAX_STOP;
	visible_top_start = 0;
	visible_bottom_stop = MAX_STOP;
}

void centering_reset(bool h, bool v)
{
	if (h) {
		horizontal_changed = true;
	}
	if (v) {
		vertical_changed = true;
	}
}

static bool cancenter(void)
{
	struct amigadisplay* ad = &adisplays[0];
	struct gfx_filterdata* fd = &currprefs.gf[ad->gf_index];

	return !currprefs.genlock_image &&
		(fd->gfx_filter_autoscale != AUTOSCALE_NORMAL &&
			fd->gfx_filter_autoscale != AUTOSCALE_RESIZE &&
			fd->gfx_filter_autoscale != AUTOSCALE_MANUAL &&
			fd->gfx_filter_autoscale != AUTOSCALE_INTEGER_AUTOSCALE &&
			fd->gfx_filter_autoscale != AUTOSCALE_CENTER);
}

static void center_image(void)
{
	struct amigadisplay *ad = &adisplays[0];
	struct vidbuf_description *vidinfo = &ad->gfxvidinfo;
	int prev_x_adjust = center_horizontal_offset;
	int prev_y_adjust = thisframe_y_adjust;

	if (!vidinfo->inbuffer) {
		return;
	}

	int w = vidinfo->inbuffer->inwidth;
	int ew = vidinfo->inbuffer->extrawidth;
	int maxdiw = denisehtotal >> hresolution_inv;
	int xoffset = 0;

	if (currprefs.gfx_overscanmode <= OVERSCANMODE_OVERSCAN && diwlastword_total > 0 && diwlastword_total > diwfirstword_total && cancenter()) {

		visible_left_border = maxdiw - w;
		visible_left_border &= ~((xshift(1, 0)) - 1);

		// display window width and left edge in output buffer pixels, same origin the line renderer uses
		int ww = (diwlastword_total - diwfirstword_total) >> hresolution_inv;
		int wx = (diwfirstword_total - frame_internal_pixel_start_cnt + (1 << RES_MAX)) >> hresolution_inv;

		if (ww < w && currprefs.gfx_xcenter == 2) {
			/* Try to center. Positive offset moves the image left, one unit is two output pixels. */
			xoffset = (wx - (w - ww) / 2) / 2;
		}

		if (!center_reset && !vertical_changed) {
			/* Would the old value be good enough? If so, leave it as it is if we want to be clever. */
			if (currprefs.gfx_xcenter == 2) {
				// keep the old offset only if the whole display window stays visible with it
				int prevx = wx - prev_x_adjust * 2;
				if (abs(xoffset - prev_x_adjust) <= 32 && prevx >= 0 && prevx + ww <= w) {
					xoffset = prev_x_adjust;
				}
			}
		}

		if (xoffset < -maxdiw / 4 || xoffset > maxdiw / 4) {
			xoffset = 0;
		}

	} else if (ew == -1) {
		// wide mode
		int hs = 0;
		visible_left_border = hs << currprefs.gfx_resolution;
		if (visible_left_border + w > maxdiw) {
			visible_left_border += (maxdiw - (visible_left_border + w) - 1) / 2;
		}
		if (visible_left_border < (hs << currprefs.gfx_resolution)) {
			visible_left_border = hs << currprefs.gfx_resolution;
		}
	} else if (ew < -1) {
		// normal
		visible_left_border = maxdiw - w;
	} else {
		if (vidinfo->inbuffer->inxoffset < 0) {
			visible_left_border = 0;
		} else {
			visible_left_border = vidinfo->inbuffer->inxoffset << currprefs.gfx_resolution;
		}
	}

	if (visible_left_border > maxdiw - 32) {
		visible_left_border = maxdiw - 32;
	}
	if (visible_left_border < 0) {
		visible_left_border = 0;
	}
	horizontal_compatibility_offset = 0;
	if (currprefs.gfx_overscanmode <= OVERSCANMODE_OVERSCAN) {
		if (ecs_denise) {
			horizontal_compatibility_offset = 1;
		} else {
			horizontal_compatibility_offset = 2;
		}
	} else if (currprefs.gfx_overscanmode == OVERSCANMODE_BROADCAST) {
		if (ecs_denise) {
			horizontal_compatibility_offset = 3;
		} else {
			horizontal_compatibility_offset = 4;
		}
	}
	visible_left_border += horizontal_compatibility_offset << currprefs.gfx_resolution;
	visible_right_border = visible_left_border + w;
	visible_left_border &= ~((1 << currprefs.gfx_resolution) - 1);
	visible_right_border &= ~((1 << currprefs.gfx_resolution) - 1);

	linetoscr_x_adjust = xoffset;
	center_horizontal_offset = xoffset;

	int max_drawn_amiga_line_tmp = max_drawn_amiga_line;
	if (max_drawn_amiga_line_tmp > vidinfo->inbuffer->inheight) {
		max_drawn_amiga_line_tmp = vidinfo->inbuffer->inheight;
	}
	max_drawn_amiga_line_tmp >>= linedbl;
	max_drawn_amiga_line_tmp -= vsync_startline;
	
	thisframe_y_adjust = minfirstline;
	if (currprefs.gfx_ycenter && cancenter()) {

		if (plffirstline_total >= 0 && (plflastline_total + 1) > plffirstline_total) {

			if (plflastline_total - plffirstline_total < max_drawn_amiga_line_tmp && currprefs.gfx_ycenter == 2) {
				thisframe_y_adjust = ((plflastline_total + 1) - plffirstline_total - max_drawn_amiga_line_tmp) / 2 + plffirstline_total;
			} else {
				thisframe_y_adjust = plffirstline_total;
			}
			thisframe_y_adjust++;

			/* Would the old value be good enough? If so, leave it as it is if we want to be clever. */
			if (!center_reset && !horizontal_changed) {
				if (currprefs.gfx_ycenter == 2 && thisframe_y_adjust != prev_y_adjust && abs(thisframe_y_adjust - prev_y_adjust) < 100) {
					if (prev_y_adjust <= plffirstline_total && prev_y_adjust + max_drawn_amiga_line_tmp > plflastline_total + 1) {
						thisframe_y_adjust = prev_y_adjust;
					}
				}
			}

		} else {

			center_reset = 2;

		}
	}

	/* Make sure the value makes sense */
	thisframe_y_adjust_real = (minfirstline - thisframe_y_adjust) << linedbl;
	if (thisframe_y_adjust_real + max_drawn_amiga_line_tmp > maxvpos_display + maxvpos_display / 2) {
		thisframe_y_adjust_real = maxvpos_display + maxvpos_display / 2 - max_drawn_amiga_line_tmp;
	}
	if (thisframe_y_adjust_real < -maxvpos_display / 2) {
		thisframe_y_adjust_real = -maxvpos_display / 2;
	}
	if (thisframe_y_adjust_real != prev_thisframe_y_adjust_real) {
		center_y_erase = true;
		prev_thisframe_y_adjust_real = thisframe_y_adjust_real;
	}
	if (prev_x_adjust != center_horizontal_offset) {
		center_y_erase = true;
	}

	max_ypos_thisframe1 = (maxvpos_display - minfirstline + maxvpos_display_vsync) << linedbl;

	if (prev_x_adjust != center_horizontal_offset || prev_y_adjust != thisframe_y_adjust) {
		int redraw = interlace_seen > 0 && linedbl ? 2 : 1;
		if (redraw > ad->frame_redraw_necessary) {
			ad->frame_redraw_necessary = redraw;
		}
	}

	vidinfo->inbuffer->xoffset = frame_internal_pixel_start_cnt;
	vidinfo->inbuffer->yoffset = minfirstline_linear << VRES_MAX;

	int linedbl = currprefs.gfx_vresolution;
	if (doublescan > 0 && interlace_seen <= 0) {
		linedbl = 0;
	}
	min_ypos_for_screen = minfirstline << linedbl;

	if (center_reset > 0) {
		center_reset--;
	}
	horizontal_changed = false;
	vertical_changed = false;
}

static int frame_res_cnt;
static int autoswitch_old_resolution;

void notice_resolution_seen(int res, bool lace)
{
	if (res > frame_res) {
		frame_res = res;
	}
	if (res > 0) {
		can_use_lores = 0;
	}
	if (!frame_res_lace && lace) {
		frame_res_lace = lace;
	}
}

static void init_drawing_frame(void)
{
	struct amigadisplay *ad = &adisplays[0];
	struct vidbuf_description *vidinfo = &ad->gfxvidinfo;
	static int frame_res_old;

	int largest_res = 0;
	int largest_count = 0;
	int largest_count_res = 0;
	for (int i = 0; i <= RES_MAX; i++) {
		if (resolution_count[i]) {
			largest_res = i;
		}
		if (resolution_count[i] >= largest_count) {
			largest_count = resolution_count[i];
			largest_count_res = i;
		}
	}
	bool resolution_detected = resolution_count[RES_LORES] || resolution_count[RES_HIRES] || resolution_count[RES_SUPERHIRES];

	if (currprefs.gfx_resolution == changed_prefs.gfx_resolution && lines_count > 0 && resolution_detected) {
		detected_screen_resolution = largest_res;
	}

	if (currprefs.gfx_resolution == changed_prefs.gfx_resolution && lines_count > 0 && resolution_detected) {

		if (currprefs.gfx_autoresolution_vga && programmedmode == 1 && vidinfo->gfx_resolution_reserved >= RES_HIRES && vidinfo->gfx_vresolution_reserved >= VRES_DOUBLE) {
			if (largest_res == RES_SUPERHIRES && (vidinfo->gfx_resolution_reserved < RES_SUPERHIRES || vidinfo->gfx_vresolution_reserved < 1)) {
				// enable full doubling/superhires support if programmed mode. It may be "half-width" only and may fit in normal display window.
				vidinfo->gfx_resolution_reserved = RES_SUPERHIRES;
				vidinfo->gfx_vresolution_reserved = VRES_DOUBLE;
				graphics_reset(false);
			}
			int newres = RES_HIRES;
			int hres = (2 * htotal) << largest_res;
			if (hres > 1150) {
				newres = RES_SUPERHIRES;
			} else {
				newres = RES_HIRES;
			}
			if (newres < RES_HIRES) {
				newres = RES_HIRES;
			}
			if (newres > RES_MAX) {
				newres = RES_MAX;
			}
			if (changed_prefs.gfx_resolution != newres) {
				autoswitch_old_resolution = RES_HIRES;
				write_log(_T("Programmed mode autores = %d -> %d (%d)\n"), changed_prefs.gfx_resolution, newres, largest_res);
				changed_prefs.gfx_resolution = newres;
				set_config_changed();
				return;
			}
		} else if (autoswitch_old_resolution == RES_HIRES) {
			autoswitch_old_resolution = 0;
			if (changed_prefs.gfx_resolution != RES_HIRES) {
				changed_prefs.gfx_resolution = RES_HIRES;
				set_config_changed();
				return;
			}
		}

		if (currprefs.gfx_autoresolution) {
			int frame_res_detected;
			int frame_res_lace_detected = frame_res_lace;

			if (currprefs.gfx_autoresolution == 1 || currprefs.gfx_autoresolution >= 100)
				frame_res_detected = largest_res;
			else if (largest_count * 100 / lines_count >= currprefs.gfx_autoresolution)
				frame_res_detected = largest_count_res;
			else
				frame_res_detected = largest_count_res - 1;
			if (frame_res_detected < 0)
				frame_res_detected = 0;
	#if 0
			static int delay;
			delay--;
			if (delay < 0) {
				delay = 50;
				write_log (_T("%d %d, %d %d %d, %d %d, %d %d\n"), currprefs.gfx_autoresolution, lines_count, resolution_count[0], resolution_count[1], resolution_count[2],
					largest_count, largest_count_res, frame_res_detected, frame_res_lace_detected);
			}
	#endif
			if (frame_res_detected >= 0 && frame_res_lace_detected >= 0) {
				if (frame_res_cnt > 0 && frame_res_old == frame_res_detected * 2 + frame_res_lace_detected) {
					frame_res_cnt--;
					if (frame_res_cnt == 0) {
						int m = frame_res_detected * 2 + frame_res_lace_detected;
						struct wh *dst = currprefs.gfx_apmode[0].gfx_fullscreen ? &changed_prefs.gfx_monitor[0].gfx_size_fs : &changed_prefs.gfx_monitor[0].gfx_size_win;
						struct wh *src = currprefs.gfx_apmode[0].gfx_fullscreen ? &currprefs.gfx_monitor[0].gfx_size_fs_xtra[m] : &currprefs.gfx_monitor[0].gfx_size_win_xtra[m];
						int nr = m >> 1;
						int nl = (m & 1) == 0 ? 0 : 1;
						int nr_o = nr;
						int nl_o = nl;

						if (currprefs.gfx_autoresolution >= 100 && nl == 0 && nr > 0) {
							nl = 1;
						}
						if (currprefs.gfx_autoresolution_minh < 0) {
							if (nr < nl)
								nr = nl;
						} else if (nr < currprefs.gfx_autoresolution_minh) {
							nr = currprefs.gfx_autoresolution_minh;
						}
						if (currprefs.gfx_autoresolution_minv < 0) {
							if (nl < nr)
								nl = nr;
						} else if (nl < currprefs.gfx_autoresolution_minv) {
							nl = currprefs.gfx_autoresolution_minv;
						}

						if (nr > vidinfo->gfx_resolution_reserved)
							nr = vidinfo->gfx_resolution_reserved;
						if (nl > vidinfo->gfx_vresolution_reserved)
							nl = vidinfo->gfx_vresolution_reserved;

						if (changed_prefs.gfx_resolution != nr || changed_prefs.gfx_vresolution != nl) {
							changed_prefs.gfx_resolution = nr;
							changed_prefs.gfx_vresolution = nl;

							write_log(_T("RES -> %d (%d) LINE -> %d (%d) (%d - %d, %d - %d)\n"), nr, nr_o, nl, nl_o,
								currprefs.gfx_autoresolution_minh, currprefs.gfx_autoresolution_minv,
								vidinfo->gfx_resolution_reserved, vidinfo->gfx_vresolution_reserved);
							set_config_changed();
						}
						if (src->width > 0 && src->height > 0) {
							if (memcmp(dst, src, sizeof(*dst))) {
								*dst = *src;
								set_config_changed();
							}
						}
						frame_res_cnt = currprefs.gfx_autoresolution_delay;
					}
				} else {
					frame_res_old = frame_res_detected * 2 + frame_res_lace_detected;
					frame_res_cnt = currprefs.gfx_autoresolution_delay;
					if (frame_res_cnt <= 0)
						frame_res_cnt = 1;
				}
			}
		}
	}
	for (int i = 0; i <= RES_MAX; i++) {
		resolution_count[i] = 0;
	}
	lines_count = 0;
	frame_res = -1;
	frame_res_lace = 0;

	if (thisframe_first_drawn_line < 0) {
		thisframe_first_drawn_line = minfirstline;
	}
	if (thisframe_first_drawn_line > thisframe_last_drawn_line) {
		thisframe_last_drawn_line = thisframe_first_drawn_line;
	}

	if (ad->frame_redraw_necessary) {
		ad->custom_frame_redraw_necessary = 1;
		ad->frame_redraw_necessary--;
	} else {
		ad->custom_frame_redraw_necessary = 0;
	}

	center_image ();

	thisframe_first_drawn_line = -1;
	thisframe_last_drawn_line = -1;
}

void putpixel(uae_u8 *buf, uae_u8 *genlockbuf, int x, xcolnr c8)
{
	if (x <= 0)
		return;

	if (genlockbuf) {
		genlockbuf[x] = 1;
	}

	uae_u32 *p = (uae_u32*)buf + x;
	*p = c8;
}

static uae_u8 *get_row(struct vidbuffer *vb, int line)
{
	// Surface allocation may be still pending due to resolution change, make sure current size is large enough
	if (!vb || line < 0 || line >= vb->height_allocated) {
		return row_tmp8;
	}
	if (vb->outwidth > vb->width_allocated) {
		return row_tmp8;
	}
	if (vb->outheight > vb->height_allocated) {
		return row_tmp8;
	}
	uae_u8 *p = vb->bufmem + line * vb->rowbytes;
	return p;
}
uae_u8 *get_row_genlock(struct vidbuffer *vb, int line)
{
	if (!row_map_genlock_buffer) {
		return NULL;
	}
	if (!vb || line < 0 || line >= vb->height_allocated) {
		return row_tmp8g;
	}
	if (vb->outwidth > vb->width_allocated) {
		return row_tmp8g;
	}
	if (vb->outheight > vb->height_allocated) {
		return row_tmp8g;
	}
	return row_map_genlock_buffer + line * vb->width_allocated;
}

static void setxlinebuffer(int monid, int line)
{
	struct vidbuf_description* vidinfo = &adisplays[monid].gfxvidinfo;


	if (line < 0 || line >= max_uae_height) {
		xlinebuffer = get_row(vidinfo->inbuffer, -1);
		xlinebuffer_genlock = NULL;

		xlinebuffer_start = xlinebuffer;
		xlinebuffer_end = xlinebuffer + (vidinfo->inbuffer->outwidth * sizeof(uae_u32));

	} else {
		xlinebuffer = get_row(vidinfo->inbuffer, line);

		xlinebuffer_start = xlinebuffer;
		xlinebuffer_end = xlinebuffer + (vidinfo->inbuffer->outwidth * sizeof(uae_u32));

		xlinebuffer_genlock = get_row_genlock(vidinfo->inbuffer, line);
		if (xlinebuffer_genlock) {
			xlinebuffer_genlock_start = xlinebuffer_genlock;
			xlinebuffer_genlock_end = xlinebuffer_genlock + (vidinfo->inbuffer->outwidth);
		}

	}
}

static uae_u8 *status_line_ptr(int monid, int line)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	int y;

	y = line - (vidinfo->inbuffer->outheight - TD_TOTAL_HEIGHT);
	xlinebuffer = get_row(vidinfo->inbuffer, line);
	xlinebuffer_genlock = get_row_genlock(vidinfo->inbuffer, line);
	return xlinebuffer;
}

static void draw_status_line(int monid, int line, int statusy)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	uae_u8 *buf = status_line_ptr(monid, line);
	if (!buf)
		return;
	if (statusy < 0)
		statusline_render(monid, buf, vidinfo->inbuffer->rowbytes, vidinfo->inbuffer->outwidth, TD_TOTAL_HEIGHT, xredcolors, xgreencolors, xbluecolors, NULL);
	else
		draw_status_line_single(monid, buf, statusy, vidinfo->inbuffer->outwidth, xredcolors, xgreencolors, xbluecolors, NULL);
}

static void draw_debug_status_line(int monid, int line)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	xlinebuffer = get_row(vidinfo->inbuffer, line);
	xlinebuffer_genlock = get_row_genlock(vidinfo->inbuffer, line);
#ifdef DEBUGGER
	debug_draw(xlinebuffer, xlinebuffer_genlock, line, vidinfo->inbuffer->outwidth, vidinfo->inbuffer->outheight, xredcolors, xgreencolors, xbluecolors);
#endif
}

#define LIGHTPEN_HEIGHT 12
#define LIGHTPEN_WIDTH 17

static const char *lightpen_cursor = {
	"------.....------"
	"------.xxx.------"
	"------.xxx.------"
	"-------.x.-------"
	"......-----......"
	".xxxx-------xxxx."
	".xxxx-------xxxx."
	"......-----......"
	"-------.x.-------"
	"------.xxx.------"
	"------.xxx.------"
	"------.....------"
};

static void draw_lightpen_cursor(int monid, int x, int y, int line, int onscreen, int lpnum)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	const char *p;
	int color1 = onscreen ? (lpnum ? 0x0ff : 0xff0) : (lpnum ? 0x0f0 : 0xf00);
	int color2 = (color1 & 0xeee) >> 1;

	setxlinebuffer(monid, line);

	p = lightpen_cursor + y * LIGHTPEN_WIDTH;
	for (int i = 0; i < LIGHTPEN_WIDTH; i++) {
		int xx = x + i - LIGHTPEN_WIDTH / 2;
		if (*p != '-' && xx >= 0 && xx < vidinfo->inbuffer->outwidth && (xx * 4 + xlinebuffer >= xlinebuffer_start && xx * 4 + xlinebuffer < xlinebuffer_end)) {
			putpixel(xlinebuffer, xlinebuffer_genlock, xx, *p == 'x' ? xcolors[color1] : xcolors[color2]);
		}
		p++;
	}
}

static void lightpen_update(struct vidbuffer *vb, int lpnum)
{
	struct vidbuf_description *vidinfo = &adisplays[vb->monitor_id].gfxvidinfo;
	if (lightpen_x[lpnum] < 0 && lightpen_y[lpnum] < 0)
		return;

	bool out = false;
	int extra = 2;

	if (lightpen_x[lpnum] < -extra)
		lightpen_x[lpnum] = -extra;
	if (lightpen_x[lpnum] >= vidinfo->inbuffer->inwidth + extra)
		lightpen_x[lpnum] = vidinfo->inbuffer->inwidth + extra;
	if (lightpen_y[lpnum] < -extra)
		lightpen_y[lpnum] = -extra;
	if (lightpen_y[lpnum] >= vidinfo->inbuffer->inheight + extra)
		lightpen_y[lpnum] = vidinfo->inbuffer->inheight + extra;
	if (lightpen_y[lpnum] >= max_ypos_thisframe1)
		lightpen_y[lpnum] = max_ypos_thisframe1;

	if (lightpen_x[lpnum] < 0 || lightpen_y[lpnum] < 0) {
		out = true;
	}
	if (lightpen_x[lpnum] >= vidinfo->inbuffer->inwidth) {
		out = true;
	}
	if (lightpen_y[lpnum] >= max_ypos_thisframe1) {
		out = true;
	}

	int cx = ((lightpen_x[lpnum] + visible_left_border) >> (1 + currprefs.gfx_resolution)) + 29;

	int cy = lightpen_y[lpnum];
	cy >>= linedbl;
	cy += minfirstline;

	cx += currprefs.lightpen_offset[0][0];
	cy += currprefs.lightpen_offset[0][1];

	if (cx <= 0x18 - 1) {
		cx = 0x18 - 1;
		out = true;
	}
	if (cy <= minfirstline_linear - 1) {
		cy = minfirstline_linear - 1;
		out = true;
	}
	if (cy >= current_linear_vpos) {
		cy = current_linear_vpos;
		out = true;
	}

	if (currprefs.lightpen_crosshair && lightpen_active) {
		if (denise_lock()) {
			for (int i = 0; i < LIGHTPEN_HEIGHT; i++) {
				int line = lightpen_y[lpnum] + i - LIGHTPEN_HEIGHT / 2 + currprefs.lightpen_offset[1][1];
				if (line >= 0 && line < max_ypos_thisframe1) {
					if (lightpen_active & (1 << lpnum)) {
						draw_lightpen_cursor(vb->monitor_id, lightpen_x[lpnum] + currprefs.lightpen_offset[1][0], i, line, cx > 0, lpnum);
					}
				}
			}
		}
	}

	lightpen_cx[lpnum] = out ? -1 : cx;
	lightpen_cy[lpnum] = out ? -1 : cy;

	//write_log("%03d*%03d\n", cx, cy);
}

static void refresh_indicator_init(void)
{
	xfree(refresh_indicator_buffer);
	refresh_indicator_buffer = NULL;
	xfree(refresh_indicator_changed);
	refresh_indicator_changed = NULL;
	xfree(refresh_indicator_changed_prev);
	refresh_indicator_changed_prev = NULL;

	if (!currprefs.refresh_indicator)
		return;

	refresh_indicator_height = 724;
	refresh_indicator_buffer = xcalloc(uae_u8, MAX_PIXELS_PER_LINE * sizeof(uae_u32) * refresh_indicator_height);
	refresh_indicator_changed = xcalloc(uae_u8, refresh_indicator_height);
	refresh_indicator_changed_prev = xcalloc(uae_u8, refresh_indicator_height);
}

bool drawing_can_lineoptimizations(void)
{
	if (currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA &&
		(currprefs.cs_cd32fmv || ((currprefs.genlock || currprefs.genlock_effects) && currprefs.genlock_image) ||
		currprefs.cs_color_burst || currprefs.gfx_grayscale || currprefs.monitoremu)) {
		return false;
	}
	if ((lightpen_active && currprefs.lightpen_crosshair) || debug_dma >= 3 || debug_heatmap >= 2) {
		return false;
	}
	if (video_recording_active) {
		return false;
	}
	return true;
}

static void draw_frame_extras(struct vidbuffer *vb, int y_start, int y_end)
{
#ifdef DEBUGGER
	if (debug_dma > 2 || debug_heatmap > 1) {
		if (denise_lock()) {
			for (int i = 0; i < vb->outheight; i++) {
				int line = i;
				draw_debug_status_line(vb->monitor_id, line);
			}
		}
	}
#endif

	if (lightpen_active) {
		if (lightpen_active & 1) {
			lightpen_update(vb, 0);
		}
		if (inputdevice_get_lightpen_id() >= 0 && (lightpen_active & 2)) {
			lightpen_update(vb, 1);
		}
	}
	if (video_recording_active) {
		denise_lock();
	}
}

extern bool beamracer_debug;

static bool specialmonitor_not_blanked(void)
{
	return specialmonitor_a2024_active();
}

static int blank_edge_color(blank_edge edge)
{
	return edge == blank_ham_left ? DEBUG_TVOVERSCAN_H_GRAYSCALE_LEFT : DEBUG_TVOVERSCAN_H_GRAYSCALE_RIGHT;
}

static void denise_flush_blanks(const struct vidbuffer *vb, int frame_width, int frame_height)
{
	if (!blankline_row_count || !vb->bufmem || vb->pixbytes <= 0) {
		return;
	}
	const int width = std::min({frame_width, vb->width_allocated, vb->rowbytes / vb->pixbytes});
	const int height = std::min({frame_height, vb->height_allocated, blankline_row_count});
	if (width <= 0) {
		return;
	}
	for (int y = 0; y < height; y++) {
		const auto& row = blanklines[y];
		auto *p = vb->bufmem + static_cast<size_t>(y) * vb->rowbytes;
		if (row.whole) {
			memset(p, DEBUG_TVOVERSCAN_V_GRAYSCALE, width * vb->pixbytes);
			continue;
		}
		for (int edge = 0; edge < blank_edge_count; edge++) {
			const auto& span = row.edges[edge];
			const int end = std::min(span.end, width);
			if (span.first < end) {
				memset(p + span.first * vb->pixbytes, blank_edge_color(static_cast<blank_edge>(edge)),
					(end - span.first) * vb->pixbytes);
			}
		}
	}
}

static void setnativeposition(struct vidbuffer *vb, int monid)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	vb->inwidth = vidinfo->inbuffer->inwidth;
	vb->inheight = vidinfo->inbuffer->inheight;
	vb->outwidth = vidinfo->inbuffer->outwidth;
	vb->outheight = vidinfo->inbuffer->outheight;
}

static void setspecialmonitorpos(struct vidbuffer *vb, int monid)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	vb->extrawidth = vidinfo->inbuffer->extrawidth;
	vb->xoffset = vidinfo->inbuffer->xoffset;
	vb->yoffset = vidinfo->inbuffer->yoffset;
	vb->inxoffset = vidinfo->inbuffer->inxoffset;
	vb->inyoffset = vidinfo->inbuffer->inyoffset;
	vb->outwidth = vidinfo->inbuffer->outwidth;
	vb->outheight = vidinfo->inbuffer->outheight;
}

static void vbcopy(struct vidbuffer *vbout, struct vidbuffer *vbin)
{
#ifdef AMIBERRY
	// Skip if both buffers point to the same memory.
	// This happens when inbuffer == outbuffer == drawbuffer (the common case
	// with line optimizations enabled), where both share amiga_surface->pixels.
	if (!vbout->locked || vbin->bufmem == vbout->bufmem) {
		return;
	}
#endif
	for (int h = 0; h < vbout->height_allocated && h < vbin->height_allocated; h++) {
		uae_u8 *dst = vbout->bufmem + h * vbout->rowbytes;
		uae_u8 *src = vbin->bufmem + h * vbin->rowbytes;
		int len = vbin->width_allocated > vbout->width_allocated ? vbout->width_allocated : vbin->width_allocated;
		memcpy(dst, src, len * vbout->pixbytes);
	}
}

static void finish_drawing_frame(bool drawlines)
{
	int monid = 0;
	bool vbcopied = false;
	struct amigadisplay *ad = &adisplays[monid];
	struct vidbuf_description *vidinfo = &ad->gfxvidinfo;
	struct vidbuffer *vbout = vidinfo->outbuffer;
	struct vidbuffer *vbin = vidinfo->inbuffer;

	if (!drawlines || !vbout || !vbin) {
		return;
	}

#ifdef AMIBERRY
	dmabuf_surface_reclaim();
#endif
	vbout->last_drawn_line = 0;
	vbout->hardwiredpositioning = false;

	draw_frame_extras(vbin, -1, -1);

#ifdef AMIBERRY
	// If a full redraw was necessary, call flush_screen to invalidate the whole texture.
	if (ad->custom_frame_redraw_necessary) {
		flush_screen(vbout, 0, 0);
	}
#endif
#ifdef WITH_SPECIALMONITORS
	// video port adapters
	if (denise_defer_blanks()) {
		if (!denise_lock()) {
			return;
		}
		const int native_width = vbin->outwidth;
		const int native_height = vbin->outheight;
		struct vidbuf_description *outvi = &adisplays[currprefs.monitoremu_mon].gfxvidinfo;
		struct amigadisplay *admon = &adisplays[currprefs.monitoremu_mon];
		struct vidbuffer *m_out = &outvi->drawbuffer;
		struct vidbuffer *m_in = &outvi->tempbuffer;
		if (init_genlock_data != specialmonitor_need_genlock()) {
			init_genlock_data = specialmonitor_need_genlock();
			init_row_map();
		}
		bool locked = true;
		bool multimon = currprefs.monitoremu_mon != 0;
		if (multimon) {
			outvi->xchange = vidinfo->xchange;
			outvi->ychange = vidinfo->ychange;
			m_in = &adisplays[monid].gfxvidinfo.tempbuffer;
			outvi->inbuffer->outwidth = m_out->outwidth;
			outvi->inbuffer->outheight = m_out->outheight;
			locked = lockscr(m_out, false, display_reset > 0);
			if (!locked) {
				emulate_specialmonitors(m_in, m_out, true);
				outvi->inbuffer->outwidth = m_out->outwidth;
				outvi->inbuffer->outheight = m_out->outheight;
				locked = lockscr(m_out, false, display_reset > 0);
			}
			vbcopy(vbout, vbin);
		} else {
			m_out = vbout;
		}
		// Positions follow the source frame; a separate output monitor keeps its own size.
		int m_out_width = m_out->outwidth;
		int m_out_height = m_out->outheight;
		setspecialmonitorpos(m_out, monid);
		if (multimon) {
			m_out->outwidth = m_out_width;
			m_out->outheight = m_out_height;
		}
		if (locked && emulate_specialmonitors(m_in, m_out, false)) {
			if (!specialmonitor_not_blanked()) {
				denise_flush_blanks(m_out, m_out->outwidth, m_out->outheight);
			}
			if (multimon) {
				// The native copy has the source geometry even if the
				// output buffer still has another mode's visible size.
				denise_flush_blanks(vbout, native_width, native_height);
			}
			if (!m_in->hardwiredpositioning) {
				setnativeposition(m_out, currprefs.monitoremu_mon);
			}
			if (!admon->specialmonitoron) {
				need_genlock_data = specialmonitor_need_genlock();
				admon->specialmonitoron = true;
				compute_framesync();
			}
		} else {
			need_genlock_data = false;
			// Keep the source raw for subsequent fields. Copy and blank before
			// compute_framesync(): it can reallocate the locked output.
			if (!multimon) {
				vbcopy(vbout, vbin);
			}
			denise_flush_blanks(vbout, native_width, native_height);
			if (admon->specialmonitoron) {
				admon->specialmonitoron = false;
				m_in->hardwiredpositioning = false;
				compute_framesync();
			}
		}
		if (multimon && locked) {
			unlockscr(m_out, -1, -1);
			render_screen(m_out->monitor_id, 1, true);
			show_screen(m_out->monitor_id, 0);
		}
		vbcopied = true;
	}

	// genlock
	specialmonitor_update_genlock();
	if (currprefs.genlock_image && (currprefs.genlock || currprefs.genlock_effects) && !currprefs.monitoremu &&
		vidinfo->tempbuffer.bufmem_allocated && currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA) {
		if (!denise_lock()) {
			return;
		}
		setspecialmonitorpos(vbout, monid);
		if (init_genlock_data != specialmonitor_need_genlock()) {
			need_genlock_data = init_genlock_data = specialmonitor_need_genlock();
			init_row_map();
			lts_request = true;
		}
		emulate_genlock(vbin, vbout, aga_genlock_features_zdclken);
		if (!vbout->hardwiredpositioning) {
			setnativeposition(vbout, monid);
		}
		vbcopied = true;
	}
#endif

#ifdef CD32
	// cd32 fmv
	if (!currprefs.monitoremu && vidinfo->tempbuffer.bufmem_allocated && currprefs.cs_cd32fmv && currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA) {
		if (!denise_lock()) {
			return;
		}
		if (cd32_fmv_active) {
			cd32_fmv_genlock(vbin, vbout);
			setnativeposition(vbout, monid);
		} else {
			vbcopy(vbout, vbin);
		}
		vbcopied = true;
	}
#endif

	// grayscale
#ifdef WITH_SPECIALMONITORS
	if (!currprefs.monitoremu && vidinfo->tempbuffer.bufmem_allocated && currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA &&
		((!currprefs.genlock && (!bplcolorburst_field && currprefs.cs_color_burst)) || currprefs.gfx_grayscale)) {
		if (!denise_lock()) {
			return;
		}
		setspecialmonitorpos(vbout, monid);
		emulate_grayscale(vbin, vbout);
		if (!vbout->hardwiredpositioning) {
			setnativeposition(vbout, monid);
		}
		vbcopied = true;
	}
#endif

	if (denise_locked) {
		if (!vbcopied) {
			vbcopy(vbout, vbin);
		}
		unlockscr(vbout, display_reset ? -2 : -1, -1);
		denise_locked = false;
	}
#ifdef AMIBERRY
	if (currprefs.gfx_auto_crop)
		auto_crop_image();
#endif
}

void check_prefs_picasso(void)
{
#ifdef PICASSO96
	for (int monid = 0; monid < MAX_AMIGAMONITORS; monid++) {
		struct amigadisplay *ad = &adisplays[monid];

		if (ad->picasso_on && ad->picasso_redraw_necessary) {
			picasso_refresh(monid);
		}
		ad->picasso_redraw_necessary = 0;

		if (ad->picasso_requested_on == ad->picasso_on && !ad->picasso_requested_forced_on) {
			continue;
		}
		 
		devices_unsafeperiod();

		if (!ad->picasso_requested_on && monid > 0) {
			ad->picasso_requested_on = ad->picasso_on;
			ad->picasso_requested_forced_on = false;
			continue;
		}

		if (ad->picasso_requested_on) {
			if (!toggle_rtg(monid, -2)) {
				ad->picasso_requested_forced_on = false;
				ad->picasso_on = false;
				ad->picasso_requested_on = false;
				continue;
			}
		}

		ad->picasso_requested_forced_on = false;
		ad->picasso_on = ad->picasso_requested_on;

		if (!ad->picasso_on) {
			clear_inhibit_frame(monid, IHF_PICASSO);
			ad->gf_index = ad->interlace_on ? GF_INTERLACE : GF_NORMAL;
		} else {
			set_inhibit_frame(monid, IHF_PICASSO);
			ad->gf_index = GF_RTG;
		}

		gfx_set_picasso_state(monid, ad->picasso_on);
		picasso_enablescreen(monid, ad->picasso_requested_on);

		notice_screen_contents_lost(monid);
		notice_new_xcolors();
		count_frame(monid);
		compute_framesync();
	}
#endif
}

void redraw_frame(void)
{
	// do not do full refresh if lagless mode
	// because last line would appear as bright line
	if (isvsync_chipset() < 0)
		return;
	finish_drawing_frame(true);
}

void full_redraw_all(void)
{
	int monid = 0;
	bool redraw = false;
	struct amigadisplay *ad = &adisplays[monid];
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	if (vidinfo->inbuffer && vidinfo->inbuffer->height_allocated) {
		notice_screen_contents_lost(monid);
		if (!ad->picasso_on) {
			redraw_frame();
			redraw = true;
		}
	}
	if (ad->picasso_on) {
		gfxboard_refresh(monid);
		redraw = true;
	}
	if (redraw) {
		render_screen(0, 1, true);
		show_screen(0, 0);
	}
}

bool vsync_handle_check(void)
{
	int monid = 0;
	struct amigadisplay *ad = &adisplays[monid];
	int changed = check_prefs_changed_gfx();
	if (changed) {
		custom_end_drawing();
	}
	if (changed > 0) {
		reset_drawing();
		notice_screen_contents_lost(monid);
		notice_new_xcolors();
	} else if (changed < 0) {
		reset_drawing();
		notice_screen_contents_lost(monid);
		notice_new_xcolors();
	}
	if (config_changed) {
		device_check_config();
	}
	return changed != 0;
}

void vsync_handle_redraw(int long_field, uae_u16 bplcon0p, uae_u16 bplcon3p, bool drawlines, bool initial)
{
	int monid = 0;
	struct amigadisplay *ad = &adisplays[monid];

	check_prefs_picasso();

	last_redraw_point++;
	if (interlace_seen <= 0 || (currprefs.gfx_iscanlines && interlace_seen > 0) || last_redraw_point >= 2 || long_field || doublescan < 0) {
		last_redraw_point = 0;

		if (!initial) {
			if (ad->framecnt == 0) {
				finish_drawing_frame(drawlines);
#ifdef AVIOUTPUT
				if (!ad->picasso_on) {
					frame_drawn(monid);
				}
#endif
			}
			count_frame(monid);
		}
#if 0
		if (interlace_seen > 0) {
			interlace_seen = -1;
		}
		else if (interlace_seen == -1) {
			interlace_seen = 0;
			if (currprefs.gfx_scandoubler && currprefs.gfx_vresolution)
				notice_screen_contents_lost();
		}
#endif

		if (ad->framecnt == 0) {
			init_drawing_frame();
		}
	} else {
#if 0
		if (isvsync_chipset()) {
			flush_screen(vidinfo->inbuffer, 0, 0); /* vsync mode */
		}
#endif
	}

	gui_flicker_led(-1, 0, 0);
	denise_accurate_mode = currprefs.cpu_memory_cycle_exact || currprefs.cs_optimizations >= DISPLAY_OPTIMIZATIONS_PARTIAL || (currprefs.cpu_model <= 68020 && currprefs.m68k_speed >= 0 && currprefs.cpu_compatible);
}

static int  dummy_lock(struct vidbuf_description *gfxinfo, struct vidbuffer *vb)
{
	return 1;
}

static void dummy_unlock(struct vidbuf_description *gfxinfo, struct vidbuffer *vb)
{
}

static void gfxbuffer_reset(int monid)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	vidinfo->drawbuffer.lockscr = dummy_lock;
	vidinfo->drawbuffer.unlockscr = dummy_unlock;
}

void allocvidbuffer(int monid, struct vidbuffer *buf, int width, int height, int depth)
{
	memset(buf, 0, sizeof (struct vidbuffer));
	buf->monitor_id = monid;
	buf->pixbytes = (depth + 7) / 8;
	buf->width_allocated = (width + 7) & ~7;
	buf->height_allocated = height;

	buf->outwidth = buf->width_allocated;
	buf->outheight = buf->height_allocated;
	buf->inwidth = buf->width_allocated;
	buf->inheight = buf->height_allocated;

	buf->rowbytes = buf->width_allocated * buf->pixbytes;
	int size = buf->rowbytes * buf->height_allocated;
	buf->realbufmem = xcalloc(uae_u8, size + 2 * buf->rowbytes);
	buf->bufmem_allocated = buf->bufmem = buf->realbufmem + buf->rowbytes;
	buf->bufmemend = buf->realbufmem + size - buf->rowbytes;
}

void freevidbuffer(int monid, struct vidbuffer *buf)
{
	if (!buf->vram_buffer) {
		xfree(buf->realbufmem);
		memset(buf, 0, sizeof (struct vidbuffer));
	}
}

void denise_clearbuffers(void)
{
	int monid = 0;
	struct amigadisplay *ad = &adisplays[monid];
	struct vidbuf_description *vidinfo = &ad->gfxvidinfo;
	if (vidinfo->outbuffer && vidinfo->outbuffer->locked) {
#ifdef AMIBERRY
		dmabuf_surface_reclaim();
#endif
		struct vidbuffer *dst = vidinfo->outbuffer;
		uae_u8 *p = dst->bufmem;
		for (int y = 0; y < dst->height_allocated; y++) {
			memset (p, 0, dst->width_allocated * dst->pixbytes);
			p += dst->rowbytes;
		}
	}
}

void reset_drawing(void)
{
	custom_end_drawing();
	denise_clear_blanks();

	int monid = 0;
	struct amigadisplay *ad = &adisplays[monid];
	struct vidbuf_description *vidinfo = &ad->gfxvidinfo;

	syncdebug = currprefs.gfx_overscanmode >= OVERSCANMODE_ULTRA;
	exthblank = 0;
	exthblanken = false;
	display_reset = 1;
	denise_sprite_blank_active = false;
	delayed_sprite_vblank_ecs = false;

	last_redraw_point = 0;

	notice_screen_contents_lost(monid);
	init_drawing_frame();

	frame_res_cnt = currprefs.gfx_autoresolution_delay;

	reset_custom_limits();

	clearbuffer(&vidinfo->drawbuffer);
	clearbuffer(&vidinfo->tempbuffer);

	center_reset = 1;
	ad->specialmonitoron = false;
	bplcolorburst_field = 1;
	ecs_genlock_features_active = false;
	aga_genlock_features_zdclken = false;
	ecs_genlock_features_colorkey = false;

	denise_reset(false);
	select_lts();

	no_denise_lol = !currprefs.cpu_memory_cycle_exact;
}

static void gen_direct_drawing_table(void)
{
#ifdef AGA
	// BYPASS grayscale color table
	for (int i = 0; i < 256; i++) {
		uae_u32 v = (i << 16) | (i << 8) | i;
		direct_colors_for_drawing_bypass.acolors[i] = CONVERT_RGB(v);
	}
#endif
}

void drawing_free(void)
{
	if (denise_thread_state == 1) {
		denise_thread_state = 2;
		uae_sem_post(&write_sem);
		while (denise_thread_state > 0) {
			sleep_millis(10);
			uae_sem_post(&write_sem);
		}
		denise_thread_state = 0;
		uae_sem_destroy(&read_sem);
		uae_sem_destroy(&write_sem);
	}
}

void drawing_init(void)
{
	int monid = 0;
	struct amigadisplay *ad = &adisplays[monid];
	struct vidbuf_description *vidinfo = &ad->gfxvidinfo;

	if (!denise_thread_state) {
		uae_sem_init(&read_sem, 0, 1);
		uae_sem_init(&write_sem, 0, 1);
		denise_thread_state = 1;
		uae_start_thread(_T("denise"), denise_thread, NULL, NULL);
	} else {
		draw_denise_line_queue_flush();
	}

	refresh_indicator_init();

	gen_pfield_tables();

	gen_direct_drawing_table();

	uae_sem_init(&gui_sem, 0, 1);
#ifdef PICASSO96
	if (!isrestore()) {
		ad->picasso_on = 0;
		ad->picasso_requested_on = 0;
		ad->gf_index = GF_NORMAL;
		gfxboard_reset_init();
		gfx_set_picasso_state(0, ad->picasso_on);
	}
#endif
	xlinebuffer = NULL;
	xlinebuffer2 = NULL;
	xlinebuffer_genlock = NULL;

	ad->inhibit_frame = 0;
	denise_afterreset = 10;

	gfxbuffer_reset(0);
	reset_drawing();
}

#if defined(AMIBERRY) && !defined(LIBRETRO)
// Cached host-monitor refresh rate in millihertz. Written ONLY on the SDL
// main thread via amiberry_hw_vsync_pacing_invalidate(); read by
// amiberry_hw_vsync_refresh_matches(), on the emulator thread (frame pacing)
// and the presentation thread (OpenGL swap interval). 0 means "not probed
// yet" or "probe failed / display not ready". Millihertz (×1000) lets us
// use std::atomic<uint32_t> (guaranteed lock-free on all targets) instead
// of std::atomic<float>, with enough precision for a ~1 Hz match tolerance.
static std::atomic<uint32_t> hw_vsync_cached_monitor_hz_x1000{0};

// Published by the active renderer only after it has successfully configured
// a presentation mode that blocks for vblank.
static std::atomic<bool> hw_vsync_cached_presentation_blocking{false};

void amiberry_hw_vsync_pacing_set_blocking(const bool blocking)
{
	hw_vsync_cached_presentation_blocking.store(blocking, std::memory_order_relaxed);
}

// Invoked on the SDL main thread in response to display / window events
// (window migrated to another display, display mode changed) and once at
// graphics_init() time. Re-probes SDL and caches the active display's
// refresh rate for the emulator thread. SDL3's SDL_GetDisplayForWindow /
// SDL_GetCurrentDisplayMode are documented as main-thread-only, so this
// function must only be called from the main thread.
void amiberry_hw_vsync_pacing_invalidate(void)
{
	const uint32_t display_id = amiberry_get_active_display_id(0);
	const float monitor_hz = display_id
		? amiberry_get_refreshrate_for_display_id(display_id)
		: 0.0f;
	const uint32_t hz_x1000 = monitor_hz > 0.0f
		? static_cast<uint32_t>(monitor_hz * 1000.0f + 0.5f)
		: 0;
	hw_vsync_cached_monitor_hz_x1000.store(hz_x1000, std::memory_order_relaxed);
}

// Returns true when the host monitor refresh matches the Amiga chipset target
// within ~1 Hz, whatever the presentation mode. Besides hardware pacing below,
// the OpenGL renderer uses it on every presented frame to pick the KMSDRM swap
// interval: a blocking flip only on a matched display. It does NOT call any
// SDL video APIs: it only reads the monitor Hz cached by the main thread.
bool amiberry_hw_vsync_refresh_matches(void)
{
	if (vblank_hz <= 0.0f)
		return false;
	const uint32_t hz_x1000 = hw_vsync_cached_monitor_hz_x1000.load(std::memory_order_relaxed);
	if (hz_x1000 == 0)
		return false;  // Main thread hasn't probed yet (or the probe failed).
	const float monitor_hz = static_cast<float>(hz_x1000) / 1000.0f;
	return std::fabs(monitor_hz - vblank_hz) < 1.0f;
}

// Returns true when blocking presentation paces the emulator at the correct
// rate: the active renderer blocks on the next vblank (SDL_GL_SwapWindow /
// SDL_RenderPresent) and the monitor refresh matches the chipset. When this is
// true we can safely use the vs>0 framewait() path (hardware pacing), which
// preserves smooth scrolling on matched setups (e.g. 50 Hz monitor + PAL).
// When false, framewait() stays on the software-timing path. This avoids the
// #1947 audio-delay scenario (60 Hz monitor + 50 Hz PAL game: swap-block would
// pace at 60 Hz).
//
// The Vulkan renderer's present path does not block on vblank (see
// vulkan_renderer.cpp), so hardware pacing is disabled there unconditionally.
//
// This runs on the emulator thread (via isvsync_chipset() → framewait()).
// It only reads the blocking-presentation capability published by the
// presentation thread and the cached monitor Hz.
static bool amiberry_hw_vsync_pacing_ok(void)
{
#ifdef USE_VULKAN
	return false;
#else
	if (!hw_vsync_cached_presentation_blocking.load(std::memory_order_relaxed))
		return false;
	return amiberry_hw_vsync_refresh_matches();
#endif
}
#elif defined(AMIBERRY)
// Libretro stub: declaration is visible via xwin.h's AMIBERRY block, so
// provide an empty body here so callers link without the full pacing logic.
void amiberry_hw_vsync_pacing_invalidate(void) {}
void amiberry_hw_vsync_pacing_set_blocking(const bool) {}
bool amiberry_hw_vsync_refresh_matches(void) { return false; }
#endif

int isvsync_chipset(void)
{
	struct amigadisplay *ad = &adisplays[0];
#ifdef AMIBERRY
	if (ad->picasso_on)
#else
	if (ad->picasso_on || currprefs.gfx_apmode[0].gfx_vsync <= 0)
#endif
		return 0;
#if defined(AMIBERRY) && !defined(LIBRETRO) && defined(USE_OPENGL) && !defined(USE_VULKAN)
	// KMSDRM OpenGL/GLES publishes blocking presentation only on the SDL 3.4+
	// interval-1 path. A matching console refresh can therefore provide
	// hardware pacing even when VSync is disabled in the emulation settings.
	if (kmsdrm_detected && amiberry_hw_vsync_pacing_ok())
		return 1;
#endif
	if (currprefs.gfx_apmode[0].gfx_vsync <= 0)
		return 0;
#ifdef AMIBERRY
#ifdef LIBRETRO
	// The core yields to the frontend when it shows a frame, and the frontend
	// calls retro_run() again at its own pace (its vsync, or a display locked
	// to the Amiga's rate). With Internal VSync on, that is the frame wait:
	// the core must not also sleep until its own deadline, or the two clocks
	// drift apart until frames miss their refresh.
	return currprefs.gfx_apmode[0].gfx_vsyncmode == 0 ? 1 : 0;
#else
	// Standard VSync (gfx_vsyncmode == 0, not Adaptive/VRR) with matched monitor
	// refresh can use hardware pacing via swap blocking. Any other combination
	// falls through to software timing — renderers still set SwapInterval
	// independently for tear prevention. Adaptive (gfx_variable_sync=1) stays on
	// software timing because SwapInterval=-1 doesn't guarantee blocking on
	// late frames.
	if (currprefs.gfx_apmode[0].gfx_vsyncmode == 0 && !currprefs.gfx_variable_sync
		&& amiberry_hw_vsync_pacing_ok())
		return 1;
	return 0;
#endif
#else
	if (currprefs.gfx_apmode[0].gfx_vsyncmode == 0)
		return 1;
	if (currprefs.m68k_speed >= 0)
		return -1;
	return currprefs.cachesize ? -3 : -2;
#endif
}

int isvsync_rtg(void)
{
	struct amigadisplay *ad = &adisplays[0];
	if (!ad->picasso_on || currprefs.gfx_apmode[1].gfx_vsync <= 0)
		return 0;
#ifdef AMIBERRY
	// RTG/Picasso modes run at their own refresh rate (often 60/70/75 Hz),
	// not chipset vblank_hz. Until we plumb the right target refresh through,
	// stay on software timing for RTG to preserve the #1947 fix.
	return 0;
#else
	if (currprefs.gfx_apmode[1].gfx_vsyncmode == 0)
		return 1;
	if (currprefs.m68k_speed >= 0)
		return -1;
	return currprefs.cachesize ? -3 : -2;
#endif
}

int isvsync(void)
{
	struct amigadisplay *ad = &adisplays[0];
	if (ad->picasso_on)
		return isvsync_rtg();
	else
		return isvsync_chipset();
}

void get_mode_blanking_limits(int *phbstop, int *phbstrt, int *pvbstop, int *pvbstrt)
{
	*pvbstop = linear_denise_vbstrt;
	*pvbstrt = linear_denise_vbstop;
	*phbstop = linear_denise_frame_hbstop & ~15;
	*phbstrt = linear_denise_frame_hbstrt & ~15;
}

#ifdef AMIBERRY
// checkhorizontal1_aga() fast reject: cnt / cnt_next values that can match a
// horizontal event position. A superset is safe; the full check still decides.
// Amiberry-local until offered upstream.
#define DENISE_HEVENT_POSITIONS 512
static uae_u8 denise_hevent_cnt[DENISE_HEVENT_POSITIONS], denise_hevent_next[DENISE_HEVENT_POSITIONS];
static int denise_hevent_marked_cnt[4], denise_hevent_marked_next[5];
static bool denise_hevent_valid;

static void denise_hevent_mark(uae_u8 *table, int *marked, int count, const int *positions)
{
	for (int i = 0; i < count; i++) {
		if (marked[i] >= 0) {
			table[marked[i]] = 0;
		}
	}
	for (int i = 0; i < count; i++) {
		const int p = positions[i];
		marked[i] = p >= 0 && p < DENISE_HEVENT_POSITIONS ? p : -1;
		if (marked[i] >= 0) {
			table[p] = 1;
		}
	}
}

static void update_horizontal_events(void)
{
	if (!denise_hevent_valid) {
		memset(denise_hevent_cnt, 0, sizeof denise_hevent_cnt);
		memset(denise_hevent_next, 0, sizeof denise_hevent_next);
		for (int &m : denise_hevent_marked_cnt) {
			m = -1;
		}
		for (int &m : denise_hevent_marked_next) {
			m = -1;
		}
		denise_hevent_valid = true;
	}
	const int cnt_positions[] = { denise_hstrt_lores, denise_hstop_lores, denise_brdstrt_lores, denise_brdstop_lores };
	const int next_positions[] = { denise_hbstrt_lores, denise_hbstop_lores, denise_phbstrt_lores, denise_phbstop_lores, denise_strlong_lores };
	denise_hevent_mark(denise_hevent_cnt, denise_hevent_marked_cnt, 4, cnt_positions);
	denise_hevent_mark(denise_hevent_next, denise_hevent_marked_next, 5, next_positions);
}
#endif

static void setup_brdblank(void)
{
	denise_brdstrt_unalign = false;
	denise_brdstop_unalign = false;
	if (aga_mode && currprefs.gfx_resolution == RES_SUPERHIRES && borderblank && denise_accurate_mode) {
		denise_brdstrt = denise_hstop - 1;
		denise_brdstop = denise_hstrt - 1;
		denise_brdstrt_lores = denise_brdstrt >> 2;
		denise_brdstop_lores = denise_brdstop >> 2;
		if (!denise_hstop_unalign) {
			denise_brdstrt_unalign = true;
		}
		if (!denise_brdstop) {
			denise_brdstop_unalign = true;
		}
	} else {
		denise_brdstrt = -1;
		denise_brdstop = -1;
	}
#ifdef AMIBERRY
	update_horizontal_events();
#endif
}

static void calchdiw(void)
{
	int hbmask = (1 << (RES_SUPERHIRES - hresolution)) - 1;

	denise_hstrt = (denise_diwstrt & 0xFF) << 2;
	denise_hstop = (denise_diwstop & 0xFF) << 2;

	// ECS Denise/AGA: horizontal DIWHIGH high bit.
	if (diwhigh_written && ecs_denise) {
		denise_hstrt |= ((denise_diwhigh >> 5) & 1) << (8 + 2);
		denise_hstop |= ((denise_diwhigh >> 13) & 1) << (8 + 2);
	} else {
		denise_hstop |= 0x100 << 2;
	}

	// AGA only: horizontal DIWHIGH hires/shres bits.
	if (diwhigh_written && aga_mode) {
		denise_hstrt |= (denise_diwhigh >> 3) & 3;
		denise_hstop |= (denise_diwhigh >> 11) & 3;
	}

	denise_hstrt_lores = denise_hstrt >> 2;
	denise_hstop_lores = denise_hstop >> 2;

	denise_hstrt &= ~hbmask;
	denise_hstop &= ~hbmask;

	denise_hstrt_unalign = (denise_hstrt & 3) != 0;
	denise_hstop_unalign = (denise_hstop & 3) != 0;

	setup_brdblank();
}

static bool aga_subpixel_collisions(void)
{
	return aga_mode && currprefs.collision_level > 0 && hresolution < RES_SUPERHIRES
		&& (denise_spr_nr_armed || denise_spr_nr_armeds || denise_res > hresolution
			|| ((bplcon1_denise >> 8) & 0x33));
}

static inline int spr_nearest_distance(const uae_u16 *positions, int count, int current, int next, int alias)
{
	if (!count) {
		return 0x7fffffff;
	}
#ifdef HAVE_NEON
	// The arm bit offsets live lanes by 8192 in lores units. Biasing the
	// two beam counters by the same amount leaves unused lanes behind them,
	// including when the counter is briefly negative after a quick strobe.
	const uint16x8_t coarse = vshrq_n_u16(vld1q_u16(positions), 2);
	const uint16x8_t cnt = vdupq_n_u16((SPRITE_XPOS_ARMED >> 2) + current);
	const uint16x8_t cnt_next = vdupq_n_u16((SPRITE_XPOS_ARMED >> 2) + next);
	const auto distance = [&](uint16x8_t x) {
		return vminq_u16(vsubq_u16(x, cnt), vsubq_u16(x, cnt_next));
	};
	const uint16x8_t bit = vdupq_n_u16(alias);
	// A negative delta wraps high, so unsigned min chooses the lowest
	// nonnegative distance to either alias and either comparator.
	const unsigned nearest = vminvq_u16(alias
		? vminq_u16(distance(vbicq_u16(coarse, bit)), distance(vorrq_u16(coarse, bit)))
		: distance(coarse));
	return nearest < 0x8000 ? (int)nearest : 0x7fffffff;
#else
	unsigned nearest = 0x7fffffff;
	for (int i = 0; i < count; i++) {
		const unsigned x = (positions[i] & (SPRITE_XPOS_ARMED - 1)) >> 2;
		const unsigned low = x & ~alias;
		const unsigned high = x | alias;
		unsigned distance = std::min(low - current, low - next);
		if (alias) {
			distance = std::min(distance, std::min(high - current, high - next));
		}
		nearest = std::min(nearest, distance);
	}
	return (int)nearest;
#endif
}

static void spr_nearest(void)
{
	denise_spr_nearestcnt = spr_nearest_distance(dprspt_xpos, denise_spr_nr_armed,
		denise_hcounter, denise_hcounter_new, denise_xposmask_mask_lores) - 2;
	if (aga_mode && denise_spr_nearestcnt > 0) {
		// Keep the countdown's 32-bit wrap when there is no future match.
		denise_spr_nearestcnt = (uae_s32)((uae_u32)denise_spr_nearestcnt
			<< (aga_subpixel_collisions() ? RES_SUPERHIRES : hresolution));
	}
}

// arm/disarm sprite
static void spr_arm(struct denise_spr *s, int state)
{
	if (state && !s->armed) {
		const int i = denise_spr_nr_armed++;
		dprspt[i] = s;
		dprspt_xpos[i] = s->xpos | SPRITE_XPOS_ARMED;
		if (i == 0 && !sprite_lts_selected) {
			select_lts();
		}
		s->armed = i + 1;
		spr_nearest();
	} else if (!state && s->armed) {
		int i = s->armed - 1;
		--denise_spr_nr_armed;
		for (; i < denise_spr_nr_armed; i++) {
			dprspt[i] = dprspt[i + 1];
			dprspt[i]->armed = i + 1;
			dprspt_xpos[i] = dprspt_xpos[i + 1];
		}
		dprspt[i] = NULL;
		dprspt_xpos[i] = 0;
		if (denise_spr_nr_armed == 0 && denise_spr_nr_armeds == 0 && sprite_lts_selected) {
			select_lts();
		}
		s->armed = 0;
		s->shiftercopydone = false;
	}
}

// arm/disarm sprite horizontal match
static void spr_arms(struct denise_spr *s, int state)
{
	if (state) {
		if (!s->armeds) {
			for (int i = 0; i < MAX_SPRITES; i++) {
				if (dprspts[i] == NULL) {
					dprspts[i] = s;
					break;
				}
			}
			denise_spr_nr_armeds++;
			s->armeds = 1;
			// Sprite start always has 1 lores pixel delay
			s->shift = 1 << RES_SUPERHIRES;
			if (denise_ecsshres) {
				s->shift >>= 1;
				// ECS Denise: only sprites 0 to 3 have hires horizontal bit.
				if (s->num >= 4) {
					s->shift = 0;
					denise_spr_may_have_zero_phase = true;
				}
			}
		}
	} else {
		for (int i = 0; i < MAX_SPRITES; i++) {
			if (dprspts[i] == s) {
				dprspts[i] = NULL;
				for (int j = i + 1; j < MAX_SPRITES; j++) {
					if (!dprspts[j]) {
						break;
					}
					dprspts[j - 1] = dprspts[j];
					dprspts[j] = NULL;
				}
				break;
			}
		}
		if (s->armeds) {
			denise_spr_nr_armeds--;
			s->armeds = 0;
			if (denise_spr_nr_armeds == 0 && sprite_lts_selected && !denise_spr_nr_armed) {
				select_lts();
			}
		}
	}
}

static void sprwrite_64_cck_aligned(int reg, uae_u64 v)
{
	int num = reg / 8;
	struct denise_spr *s = &dspr[num];

	if (s->armed && s->xpos_lores == denise_hcounter) {
		s->dataas64 = s->dataa64_delayed;
		s->databs64 = s->datab64_delayed;
		spr_arms(s, 1);
		s->shiftercopydone = true;
	}
}

static void sprwrite_64(int reg, uae_u64 v)
{
	int num = reg / 8;
	struct denise_spr *s = &dspr[num];
	bool second = (reg & 2) != 0;

	if (second) {
		s->datab64 = v;
	} else {
		s->dataa64 = v;
	}
}

/*
 SPRxDATA and SPRxDATB is moved to shift register when SPRxPOS matches.

 When copper writes to SPRxDATx exactly when SPRxPOS matches:
 - If sprite low x bit (SPRCTL bit 0) is not set, shift register copy
   is done first (previously loaded SPRxDATx value is shown) and then
   new SPRxDATx gets stored for future use.
 - If sprite low x bit is set, new SPRxDATx is stored, then SPRxPOS
   matches and value written to SPRxDATx is visible.

 - Writing to SPRxPOS when SPRxPOS matches: shift register
   copy is always done first, then new SPRxPOS value is stored
   for future use.
*/

// SPRxDATA write arm happens 0.5 CCK later than SPRxDATA sprite pattern write.
static void sprwrite_data_arm(int reg, uae_u16 V)
{
	int num = reg / 8;
	struct denise_spr *s = &dspr[num];

	if ((reg & (0x02 | 0x04)) == 0x04) {
		// if same cycle would arm the sprite and match it, match is missed
		if (!s->armed && (s->xpos & (1 << 2)) && s->xpos - (1 << 2) == (denise_hcounter << 2)) {
			return;
		}
		spr_arm(s, 1);
	}
}

static void sprwrite(int reg, uae_u16 v)
{
	int num = reg / 8;
	struct denise_spr *s = &dspr[num];
	bool dat = (reg & 4) != 0;
	bool second = (reg & 2) != 0;

	// If SPRxDATx is written and sprite X matches and sprite was already armed,
	// old value matches and shifter copy is done first.
	// (For example Hybris score board)
	if (dat && s->armed && s->xpos_lores == denise_hcounter) {
		s->dataas = s->dataa;
		s->databs = s->datab;
		s->dataas64 = s->dataa64;
		s->databs64 = s->datab64;
		spr_arms(s, 1);
		s->shiftercopydone = true;
	}

	if (dat) {
		if (second) {
			s->datab = v;
			if (!aga_mode) {
				s->datab64 = v;
				s->datab64_delayed = v;
			}
		} else {
			s->dataa = v;
			if (!aga_mode) {
				s->dataa64 = v;
				s->dataa64_delayed = v;
			}
		}
	} else {
		if (second) {
			s->ctl = v;
			spr_arm(s, 0);
		} else {
			s->pos = v;
		}
		int sprxp = (s->pos & 0xff) * 2 + (s->ctl & 1);
		s->xpos_lores = sprxp;
		sprxp <<= 2;
		if (aga_mode) {
			if (s->ctl & 0x10) {
				sprxp |= 2;
			}
			if (s->ctl & 0x08) {
				sprxp |= 1;
			}
		} else if (ecs_denise) {
			// ECS Denise: only sprites 0 to 3 have hires x position bit.
			if (num <= 3 && (s->ctl & 0x10)) {
				sprxp |= 2;
			}
		}
		s->xpos = sprxp;
		dspr[num & ~1].attached = (dspr[num | 1].ctl & 0x80) != 0;
		if (s->armed) {
			dprspt_xpos[s->armed - 1] = sprxp | SPRITE_XPOS_ARMED;
			spr_nearest();
		}
	}
}

static void check_lts_request(void)
{
	if (lts_request) {
		select_lts();
	}
}

static void setbplmode(void)
{
	bplham = (bplcon0_denise & 0x800) != 0;
	bpldualpf = (bplcon0_denise & 0x400) && !denise_ecsshres;
	bplehb = (denise_planes == 6 || (!aga_mode && denise_planes == 7)) && !bplham && !bpldualpf && (!ecs_denise || !(bplcon2_denise & 0x200));

	// BYPASS: HAM and EHB select bits are ignored
	bpland = 0xff;
	bplbypass = (bplcon0_denise & 0x20) != 0 && aga_mode;
	p_xcolors = xcolors;
	p_acolors = denise_colors.acolors;
	if (bplbypass) {
		if (bplham && denise_planes == 6) {
			bpland = 0x0f;
		}
		if (bplham && denise_planes == 8) {
			bpland = 0xfc;
		}
		bplham = 0;
		if (bplehb) {
			bpland = 0x1f;
		}
		bplehb = 0;
		p_acolors = direct_colors_for_drawing_bypass.acolors;
	}

	int bplmodeo = bplmode;
	int bplmode_next;
	if (bplham) {
		bplmode_next = CMODE_HAM;
	} else if (bpldualpf) {
		bplmode_next = CMODE_DUALPF;
	} else if (bplehb && bplehb_eke) {
		bplmode_next = CMODE_EXTRAHB_ECS_KILLEHB;
	} else if (bplehb) {
		bplmode_next = CMODE_EXTRAHB;
	} else {
		bplmode_next = CMODE_NORMAL;
	}

	// AGA EHB switch has extra hires pixel delay
	if (aga_mode && bplmode_next == CMODE_EXTRAHB && bplmodeo != CMODE_EXTRAHB) {
		bplmode_new = bplmode_next;
		aga_unalign0++;
		lts_request = true;
	} else if (aga_mode && bplmode_next != CMODE_EXTRAHB && bplmodeo == CMODE_EXTRAHB) {
		bplmode_new = bplmode_next;
		aga_unalign0++;
		lts_request = true;
	} else {
		bplmode = bplmode_new = bplmode_next;
		if (bplmodeo != bplmode) {
			lts_request = true;
		}
	}
}

static void update_specials(void)
{
	decode_specials = 0;
	if (!aga_mode) {
		// OCS/ECS feature if plf2pri>=5 and plane 5 bit is set: value is always 16 (SWIV scoreboard)
		if ((bplmode == CMODE_NORMAL || bplmode == CMODE_EXTRAHB || bplmode == CMODE_EXTRAHB_ECS_KILLEHB) && denise_planes >= 5 && plf2pri >= 5) {
			decode_specials = 1;
		}
		// OCS/ECS DPF feature: if matching plf2pri>=5: value is always 0 (Running man / Scoopex logo)
		if (bplmode == CMODE_DUALPF && (plf1pri >= 5 || plf2pri >= 5)) {
			decode_specials = 2;
		}
	}
}

static void update_genlock(void)
{
	ecs_genlock_features_active = (ecs_denise && ((bplcon2_denise & 0x0c00) || bordertrans)) ||
		(currprefs.genlock_effects ? 1 : 0) || (aga_mode && (bplcon3_denise & 0x004) && (bplcon0_denise & 1));
	if (ecs_genlock_features_active) {
		ecs_genlock_features_colorkey = currprefs.ecs_genlock_features_colorkey_mask[0] || currprefs.ecs_genlock_features_colorkey_mask[1] ||
			currprefs.ecs_genlock_features_colorkey_mask[2] || currprefs.ecs_genlock_features_colorkey_mask[3];
		ecs_genlock_features_mask = currprefs.ecs_genlock_features_plane_mask;
		aga_genlock_features_zdclken = false;
		if (bplcon2_denise & 0x0800) {
			ecs_genlock_features_mask = 1 << ((bplcon2_denise >> 12) & 7);
		}
		if (bplcon2_denise & 0x0400) {
			ecs_genlock_features_colorkey = true;
		}
		if ((bplcon3_denise & 0x0004) && (bplcon0_denise & 1)) {
			aga_genlock_features_zdclken = true;
		}
	}
}

static void update_bplcon1(void)
{
	if (!aga_mode) {
		if (ecs_denise && (reswitch_unalign == 1 || reswitch_unalign < 0)) {
			return;
		}
		if (!ecs_denise && (reswitch_unalign == 1 || reswitch_unalign == 2 || reswitch_unalign < 0)) {
			return;
		}
	}

	int bplcon1_hr[2];
	int delay1 = (bplcon1_denise & 0x0f) | ((bplcon1_denise & 0x0c00) >> 6);
	int delay2 = ((bplcon1_denise >> 4) & 0x0f) | (((bplcon1_denise >> 4) & 0x0c00) >> 6);
	int mask = 3 >> hresolution;
	bool wasoddeven = bplcon1_shift_full[0] != bplcon1_shift_full[1];

	bplcon1_shift_mask = fetchmode_mask_denise >> denise_res;

	bplcon1_shift[0] = delay1;
	bplcon1_shift[1] = delay2;

	bplcon1_shift[0] &= bplcon1_shift_mask;
	bplcon1_shift[1] &= bplcon1_shift_mask;

	bplcon1_hr[0] = (bplcon1_denise >> 8) & 3;
	bplcon1_hr[1] = (bplcon1_denise >> 12) & 3;
	
	bplcon1_shift_full[0] = (bplcon1_shift[0] << 2) | bplcon1_hr[0];
	bplcon1_shift_full[1] = (bplcon1_shift[1] << 2) | bplcon1_hr[1];

	bplcon1_shift_mask_full = (bplcon1_shift_mask << 2) | 3;

	int bplcon1_hr_mask = 0;//3 >> denise_res;

	if (!aga_mode) {
		bplcon1_shift_full[0] &= ~mask;
		bplcon1_shift_full[1] &= ~mask;
	}

	bplcon1_shift_full_masked[0] = bplcon1_shift_full[0] & ~(bplcon1_hr_mask | mask);
	bplcon1_shift_full_masked[1] = bplcon1_shift_full[1] & ~(bplcon1_hr_mask | mask);

	if (wasoddeven != (bplcon1_shift_full[0] != bplcon1_shift_full[1])) {
		lts_request = true;
	}
}

static void get_shres_pix(uae_u8 p0, uae_u8 p1, uae_u32 *dpix0, uae_u32 *dpix1)
{
	uae_u16 v;

	// Only two bitplanes exist in ECS superhires: the fast line buffer can hold more.
	uae_u8 off = ((p1 & 3) * 4) + (p0 & 3);
	uae_u16 rgb = denise_colors.color_regs_ecs[off];
	v = (rgb & 0xccc) << 0;
	v |= v >> 2;
	*dpix0 = xcolors[v];
	v = (rgb & 0x333) << 2;
	v |= v >> 2;
	*dpix1 = xcolors[v];
}
static void get_shres_pix_genlock(uae_u8 p0, uae_u8 p1, uae_u32 *dpix0, uae_u32 *dpix1, uae_u8 *gpix0, uae_u8 *gpix1)
{
	uae_u16 v;
	uae_u8 off = ((p1 & 3) * 4) + (p0 & 3);
	uae_u16 rgb = denise_colors.color_regs_ecs[off];
	v = (rgb & 0xccc) << 0;
	v |= v >> 2;
	*dpix0 = xcolors[v];
	*gpix0 = (uae_u8)v;
	v = (rgb & 0x333) << 2;
	v |= v >> 2;
	*gpix1 = (uae_u8)v;
	*dpix1 = xcolors[v];
}

static void update_bordercolor(void)
{
	if (borderblank) {
		bordercolor = fullblack;
		if (currprefs.gfx_overscanmode >= OVERSCANMODE_ULTRA) {
			bordercolor = denise_colors.acolors[0];
			bordercolor |= 0x01000000;
		}
		bordercolor_ecs_shres = 0;
	} else {
		bordercolor = denise_colors.acolors[0];
		get_shres_pix(0, 0, &bordercolor_ecs_shres, &bordercolor_ecs_shres);
	}
	setup_brdblank();
}

static void update_hblank(void)
{
	if (exthblankon_aga) {
		int hbmask = (1 << (RES_SUPERHIRES - hresolution)) - 1;

		denise_phbstrt = hbstrt_denise_reg & 0xff;
		denise_phbstop = hbstop_denise_reg & 0xff;
		denise_phbstrt_lores = (denise_phbstrt << 1) | ((hbstrt_denise_reg >> 10) & 1);
		denise_phbstop_lores = (denise_phbstop << 1) | ((hbstop_denise_reg >> 10) & 1);
		denise_phbstrt <<= 3;
		denise_phbstop <<= 3;
		denise_phbstrt |= (hbstrt_denise_reg >> 8) & 7;
		denise_phbstop |= (hbstop_denise_reg >> 8) & 7;

		denise_phbstrt &= ~hbmask;
		denise_phbstop &= ~hbmask;

		denise_phbstrt_unalign = (denise_phbstrt & 3) != 0;
		denise_phbstop_unalign = (denise_phbstop & 3) != 0;

	} else {

		denise_phbstrt = -1;
		denise_phbstop = -1;
		denise_phbstrt_lores = -1;
		denise_phbstop_lores = -1;
		denise_phbstrt_unalign = false;
		denise_phbstop_unalign = false;

	}

	denise_hbstrt_lores = ecs_denise ? 0x10 : 0x0f;
	denise_hbstop_lores = ecs_denise ? 0x5d : 0x5d;

	denise_strlong_lores = ecs_denise || denisea1000 ? 0x0f : 0x11;
	denise_strlong_hd = denise_strlong_lores << 2;
	denise_strlong_unalign = false;
	if (aga_mode && hresolution == RES_SUPERHIRES) {
		denise_strlong_hd += 1;
		denise_strlong_unalign = true;
	}
#ifdef AMIBERRY
	update_horizontal_events();
#endif
}

static void update_sprres_set(void)
{
	denise_spr_add = 1 << hresolution_inv;
	denise_spr_shiftsize = 1 << (RES_SUPERHIRES - denise_sprres);
}

static void update_sprres(void)
{
	int sr = (bplcon3_denise >> 6) & 3;
	if (!aga_mode) {
		sr = 0;
	}
	int odenise_sprres = denise_sprres;
	switch (sr)
	{
		case 0:
		default:
		denise_sprres = denise_res == RES_SUPERHIRES ? RES_HIRES : RES_LORES;
		break;
		case 1:
		denise_sprres = RES_LORES;
		break;
		case 2:
		denise_sprres = RES_HIRES;
		break;
		case 3:
		denise_sprres = RES_SUPERHIRES;
		break;
	}
	update_sprres_set();
	if (odenise_sprres != denise_sprres) {
		lts_request = true;
	}
}

static void update_ecs_features(void)
{
	bool ecsena = ecs_denise && (bplcon0_denise & 1) != 0;
	exthblankon_aga = aga_mode && (bplcon3_denise & 1) && ecsena;
	exthblankon_ecs = (bplcon3_denise & 1) && ecsena;
	exthblankon_ecsonly = exthblankon_ecs && !exthblankon_aga;
	borderblank = (bplcon3_denise & 0x20) && ecsena;
	bordertrans = (bplcon3_denise & 0x10) && ecsena;
	bordersprite = (bplcon3_denise & 0x02) && (!borderblank || currprefs.gfx_overscanmode >= OVERSCANMODE_ULTRA) && ecsena && aga_mode;
	sprite_hidden_mask = 1;
	if (exthblankon_ecsonly) {
		denise_vblank_active = false;
		denise_blank_active2 = denise_hblank_active || denise_vblank_active;
	}
	if (bordersprite) {
		sprites_hidden2 = 0;
		sprites_hidden = 0;
		sprite_hidden_mask = 0;
	} else {
		if (!bpl1dat_trigger) {
			sprites_hidden2 |= 2;
		}
		if (!denise_hdiw) {
			sprites_hidden2 |= 1;
		}
	}
	update_hblank();
	update_bordercolor();
	exthblanken = exthblankon_aga || exthblankon_ecs;
	if (!exthblanken) {
		extblank = false;
	}
}

static void update_fmode(void)
{
	int oplanes = denise_planes;
	denise_planes = GET_PLANES(bplcon0_denise);
	if (denise_bplfmode == 0 && denise_res > 0 && denise_planes > 4) {
		denise_planes = 0;
	}
	if (denise_bplfmode == 0 && denise_res > 1 && denise_planes > 2) {
		denise_planes = 0;
	}
	if (denise_bplfmode == 1 && denise_res > 1 && denise_planes > 4) {
		denise_planes = 0;
	}
	int osize = fetchmode_size_denise;
	fetchmode_size_denise = 16 << bpldat_fmode;
	fetchmode_mask_denise = fetchmode_size_denise - 1;
	update_bplcon1();
	if (oplanes != denise_planes || osize != fetchmode_size_denise) {
		lts_request = true;
	}
}

static void expand_bplcon4_spr(uae_u16 v)
{
	uae_u16 o = bplcon4_denise;
	bplcon4_denise &= 0xff00;
	bplcon4_denise |= v & 0x00ff;
	// Sprite bank change is 1 hires pixel faster than bitplane XOR change
	if (aga_mode && bplcon4_denise_sbase != (bplcon4_denise & 0x00ff)) {
		bplcon4_denise_sbase = bplcon4_denise & 0xff;
		sbasecol2[0] = ((bplcon4_denise_sbase >> 4) & 15) << 4;
		sbasecol2[1] = ((bplcon4_denise_sbase >> 0) & 15) << 4;
		aga_unalign1++;
	}
}

static void expand_bplcon4_bm(uae_u16 v)
{
	bplcon4_denise &= 0x00ff;
	bplcon4_denise |= v & 0xff00;
	// Sprite bank change is 1 hires pixel faster than bitplane XOR change
	if (aga_mode && (bplcon4_denise >> 8) != bplcon4_denise_xor_val2) {
		bplcon4_denise_xor_val2 = bplcon4_denise >> 8;
		aga_unalign1++;
	}
}

static void expand_bplcon3(uae_u16 v)
{
	bplcon3_denise = v;
	select_dpf_lookup_aga();
	update_ecs_features();
	update_sprres();
	update_genlock();
	check_lts_request();
}

static void expand_bplcon2(uae_u16 v)
{
	bplcon2_denise = v;
	plf1pri = bplcon2_denise & 7;
	plf2pri = (bplcon2_denise >> 3) & 7;
	plf_sprite_mask = 0xFFFF0000 << (4 * plf2pri);
	plf_sprite_mask |= (0x0000FFFF << (4 * plf1pri)) & 0xFFFF;
	bpldualpfpri = (bplcon2_denise & 0x40) == 0x40;

	if (aga_mode) {
		dpf_lookup = bpldualpfpri ? dblpf_ind2_aga : dblpf_ind1_aga;
	} else {
		dpf_lookup = bpldualpfpri ? dblpf_ind2 : dblpf_ind1;
	}
	select_dpf_lookup_aga();

	bool bplehb_eke_o = bplehb_eke;
	bplehb_eke = false;
	if (ecs_denise) {
		// Check for KillEHB bit in ECS/AGA
		bplehb_eke = (bplcon2_denise & 0x0200) != 0;
	}
	bplehb_mask = denisea1000_noehb ? 0x1f : 0x3f;
	if (bplehb_eke_o != bplehb_eke) {
		setbplmode();
	}

	update_specials();
	check_lts_request();
}

static void expand_bplcon1(uae_u16 v)
{
#if DISABLE_BPLCON1
	v = 0;
#endif

	if (!aga_mode) {
		v &= 0x00ff;
	}
	bplcon1_denise = v;
	update_bplcon1();
	check_lts_request();
}

int getvresolution(void)
{
	int v = currprefs.gfx_vresolution;
	if (v < 0) {
		return 0;
	}
	return v;
}

int gethresolution(void)
{
	int h = currprefs.gfx_resolution - doublescan2xx;
	if (h < 0) {
		h = 0;
	}
	if (h > RES_MAX2X) { 
		h = RES_MAX2X;
	}
	if (autoswitch_old_resolution == RES_HIRES && currprefs.gfx_resolution == RES_SUPERHIRES) {
		h--;
	}
	return h;
}

static void sethresolution(void)
{
	int hres = hresolution;

	hresolution = currprefs.gfx_resolution;
	doublescan2xx = 0;
	if (doublescan == 1) {
		hresolution++;
		if (hresolution > RES_SUPERHIRES) {
			hresolution = RES_SUPERHIRES;
			doublescan2xx = 1;
		}
	}
	hresolution_inv = RES_MAX - hresolution;

	if (hres != hresolution) {
		lts_request = true;
	}
}

static void setlasthamcolor(void)
{
	if (aga_mode) {
		ham_lastcolor = denise_colors.color_regs_aga[last_bpl_pix];
	} else {
		ham_lastcolor = denise_colors.color_regs_ecs[last_bpl_pix];
	}
}

static void expand_bplcon0_early(uae_u16 v)
{
	if (!aga_mode) {

		int ores = denise_res;
		int nres = GET_RES_DENISE(v);
		if (ores == RES_LORES && nres == RES_HIRES) {
			if (ecs_denise) {
				reswitch_unalign = 3;
			} else {
				reswitch_unalign = 3;
			}
		}

	} else {

#if 0
		// shres resolution change in AGA is 1 lores pixel earlier
		if (denise_res != GET_RES_DENISE(v)) {
			bplcon0_res_unalign = true;
			bplcon0_res_unalign_res = GET_RES_DENISE(v);
			aga_unalign0 += 2;
			aga_unalign1 += 2;
		}
#endif

	}
}

#if 0
static void expand_bplcon0_unaligned(void)
{
	bplcon0_res_unalign = false;
	denise_res = bplcon0_res_unalign_res;
	denise_res_size = 1 << denise_res;
	sethresolution();
	setbplmode();
	update_fmode();
	update_specials();
	update_sprres();
	check_lts_request();
}
#endif

static void expand_bplcon0(uae_u16 v)
{
	uae_u16 old = bplcon0_denise;
	if (!ecs_denise) {
		v &= ~0x00F1;
	} else if (!aga_mode) {
		v &= ~0x00B0;
	}
	v &= ~((currprefs.cs_color_burst ? 0x0000 : 0x0200) | 0x0100 | 0x0080 | 0x0020);

	if ((v & 0x800) && !(bplcon0_denise & 0x800)) {
		setlasthamcolor();
	}

	bplcon0_denise = v;

	if (denise_res != GET_RES_DENISE(bplcon0_denise)) {
		lts_request = true;
	}

	if (denise_planes != GET_PLANES(bplcon0_denise)) {
		lts_request = true;
	}

	denise_res = GET_RES_DENISE(bplcon0_denise);
	denise_res_size = 1 << denise_res;
	denise_ecsshres = denise_res == RES_SUPERHIRES && ecs_denise_only;
	sethresolution();
	denise_planes = GET_PLANES(bplcon0_denise);
	bplcolorburst = (bplcon0_denise & 0x200) != 0;
	if (!bplcolorburst) {
		bplcolorburst_field = 0;
	}

#if 0
	if (!aga_mode) {
		if (ores == RES_HIRES && denise_res == RES_LORES) {
			//reswitch_unalign = -1;
		}
	}
#endif

	setbplmode();
	update_fmode();
	update_specials();
	update_sprres();
	if ((old & 1) != (bplcon0_denise & 1)) {
		update_ecs_features();
		update_genlock();
	}
	check_lts_request();
}

static void expand_fmode(uae_u16 v)
{
	if (!aga_mode) {
		v = 0;
	}
	fmode_denise = v;
	denise_xposmask = (v & 0x8000) ? 0x0ff : 0x1ff;
	denise_xposmask_mask_lores = (v & 0x8000) ? 0x100 : 0x000;
	denise_xposmask <<= 2;
	denise_xposmask |= hresolution == RES_SUPERHIRES ? 3 : (hresolution == RES_HIRES ? 2 : 0);

	int fm = denise_bplfmode;
	denise_bplfmode = (v & 3) == 3 ? 2 : (v & 3) == 0 ? 0 : 1;
	v >>= 2;
	denise_sprfmode = (v & 3) == 3 ? 2 : (v & 3) == 0 ? 0 : 1;
	denise_sprfmode64 = denise_sprfmode == 2;
	denise_bplfmode64 = denise_bplfmode == 2;
	update_fmode();
	check_lts_request();
}

static void expand_colmask(void)
{
	sprcolmask = 0x40 | 0x10 | 0x04 | 0x01;
	if (clxcon & (1 << 15)) {
		sprcolmask |= 0x80;
	}
	if (clxcon & (1 << 14)) {
		sprcolmask |= 0x20;
	}
	if (clxcon & (1 << 13)) {
		sprcolmask |= 0x08;
	}
	if (clxcon & (1 << 12)) {
		sprcolmask |= 0x02;
	}

	clxcon_bpl_enable = (clxcon >> 6) & 63;
	clxcon_bpl_match = clxcon & 63;
	if (aga_mode) {
		clxcon_bpl_match |= (clxcon2 & (0x01 | 0x02)) << 6;
		clxcon_bpl_enable |= clxcon2 & (0x40 | 0x80);
	}
	clxcon_bpl_match &= clxcon_bpl_enable;
	clxcon_bpl_enable_55 = clxcon_bpl_enable & 0x55;
	clxcon_bpl_enable_aa = clxcon_bpl_enable & 0xaa;
	clxcon_bpl_match_55 = clxcon_bpl_match & 0x55;
	clxcon_bpl_match_aa = clxcon_bpl_match & 0xaa;

	// create bpl to bpl (CLXDAT bit 0) collision table
	int clxcon_bpl_enable2 = clxcon_bpl_enable;
	int clxcon_bpl_match2 = clxcon_bpl_match;
	if (currprefs.collision_level < 3) {
		clxcon_bpl_enable2 = 0;
		clxcon_bpl_match2 = 0;
	}
	bool bplalwayson = currprefs.collision_level >= 3 && clxcon_bpl_enable2 == 0;
	if (clxcon_bpl_enable_o != clxcon_bpl_enable2 || clxcon_bpl_match_o != clxcon_bpl_match2) {
		for (int i = 0; i < (aga_mode ? 256 : 64); i++) {
			uae_u8 m = i & clxcon_bpl_enable;
			if (m == (clxcon_bpl_enable2 & clxcon_bpl_match2) || bplalwayson) {
				bplcoltable[i] = 0x0001;
			} else {
				bplcoltable[i] = 0x0000;
			}
		}
		clxcon_bpl_enable_o = clxcon_bpl_enable2;
		clxcon_bpl_match_o = clxcon_bpl_match2;
	}
}

static void expand_clxcon(uae_u16 v)
{
	clxcon = v;
	clxcon2 = 0;
	expand_colmask();
}
static void expand_clxcon2(uae_u16 v)
{
	clxcon2 = v;
	expand_colmask();
}

static void set_strlong(void)
{
	denise_strlong_seen = true;
	denise_strlong_seen_delay = STRLONG_SEEN_DELAY;
	if (no_denise_lol) {
		int add = 1 << hresolution;
		denise_strlong = false;
		denise_strlong_fast = true;
		denise_lol_shift_enable = true;
		denise_lol_shift_prev = add;
		return;
	}
	denise_strlong = true;
	if (!strlong_emulation) {
		write_log("STRLONG strobe emulation activated.\n");
		strlong_emulation = true;
		select_lts();
	}
}
static void copy_strlong(void)
{
	lol = denise_strlong ? 1 : 0;
	lol_fast = denise_strlong_fast ? 1 : 0;
	if (denisea1000) {
		memset(dtbuf, 0, sizeof(dtbuf));
	}
}
static void reset_strlong(void)
{
	denise_strlong = false;
	denise_strlong_fast = false;
}

void denise_reset(bool hard)
{
	static int dummyint = 0;
	static struct dma_rec dummydrec = { 0 };

	custom_end_drawing();
	dummyint = 0;
	memset(&dummydrec, 0, sizeof(dummydrec));
	memset(chunky_out, 0, sizeof(chunky_out));
	memset(dpf_chunky_out, 0, sizeof(dpf_chunky_out));
	debug_dma_dhpos_odd = &dummyint;
	debug_dma_ptr = &dummydrec;
	denise_cycle_half = 0;
	denise_strlong = false;
	denise_strlong_fast = false;
	rga_denise_fast_read.store(0, std::memory_order_relaxed);
	rga_denise_fast_write.store(0, std::memory_order_relaxed);
	rga_queue_write = rga_queue_read = 0;
	denise_lol_shift_enable = false;
	denise_lol_shift_prev = 0;
	if (hard) {
		strlong_emulation = false;
		denise_res = 0;
		denise_planes = 0;
		fmode_denise = 0;
		delayed_fmode = 0;
		bplcon0_denise = 0;
		bplcon3_denise = 0x0c00;
		bplcon4_denise = 0x0011;
		denise_ecsshres = false;
		clxcon_bpl_enable = -1;
		clxcon_bpl_match = -1;
		memset(bplcoltable, 0, sizeof(bplcoltable));
		denise_xposmask = 0xffff;
		sbasecol[0] = 16;
		sbasecol[1] = 16;
		sbasecol2[1] = 16;
		sbasecol2[0] = 16;
		for (int i = 0; i < MAX_SPRITES; i++) {
			struct denise_spr *s = &dspr[i];
			memset(s, 0, sizeof(struct denise_spr));
			s->num = i;
			s->armeds = 0;
			dprspt[i] = NULL;
			dprspt_xpos[i] = 0;
			dprspts[i] = NULL;
		}
		denise_spr_nr_armed = 0;
		denise_spr_nr_armeds = 0;
		denise_spr_may_have_zero_phase = false;
		denise_diwhigh = 0;
		denise_diwhigh2 = -1;
		diwhigh_written = false;
	}
	bplcon4_denise_sbase = -1;
	update_sprres_set();
	denise_bplfmode64 = denise_sprfmode64 = false;
	denise_hdiw = false;
	denise_blank_active = false;
	denise_hblank = false;
	denise_phblank = false;
	denise_vblank = false;
	denise_vblank_ocs_prev = false;
	denise_hblank_active = false;
	denise_vblank_active = false;
	denise_blank_active = denise_blank_active2 = false;
	denise_blank_enabled = currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA;
	extblank = false;
	last_bpl_pix = 0;
	decode_specials = 0;
	decode_specials_debug = currprefs.gfx_overscanmode >= OVERSCANMODE_ULTRA ? 2 : (currprefs.display_calibration ? 1 : 0);
	if (debug_dma == 2) {
		decode_specials_debug |= 0x100;
	}
	debug_special_hvsync = currprefs.gfx_overscanmode == OVERSCANMODE_ULTRA + 1;
	debug_special_csync = currprefs.gfx_overscanmode == OVERSCANMODE_ULTRA + 2;
	denise_csync_blanken = false;
	aga_delayed_color_idx = -1;
	sprite_pixdata = 0;
	aga_unalign0 = 0;
	aga_unalign1 = 0;
	spr_unalign_reg[0] = 0;
	spr_unalign_reg[1] = 0;
	bpl1dat_unalign = 0;
	reswitch_unalign = 0;
	for (int i = 0; i < 256; i++) {
		uae_u16 v = 0;
		if (i & (0x01 | 0x02)) { // 0/1
			if (i & (0x04 | 0x08)) { // 2/3
				v |= 0x0200;
			}
			if (i & (0x10 | 0x20)) { // 4/5
				v |= 0x0400;
			}
			if (i & (0x40 | 0x80)) { // 6/7
				v |= 0x0800;
			}
		}
		if (i & (0x04 | 0x08)) { // 2/3
			if (i & (0x10 | 0x20)) { // 4/5
				v |= 0x1000;
			}
			if (i & (0x40 | 0x80)) { // 6/7
				v |= 0x2000;
			}
		}
		if (i & (0x10 | 0x20)) { // 4/5
			if (i & (0x40 | 0x80)) { // 6/7
				v |= 0x4000;
			}
		}
		sprcoltable[i] = v;
	}
	for (int i = 0; i < 256; i++) {
		uae_u16 v = 0;
		if (i & (0x01 | 0x02)) { // 0/1
			v |= 0x02;
		}
		if (i & (0x04 | 0x08)) { // 2/3
			v |= 0x04;
		}
		if (i & (0x10 | 0x20)) { // 4/5
			v |= 0x08;
		}
		if (i & (0x40 | 0x80)) { // 6/7
			v |= 0x10;
		}
		sprbplcoltable[i] = v;
	}
	clxcon_bpl_enable_o = -1;
	clxcon_bpl_match_o = -1;
	expand_bplcon0(bplcon0_denise);
	expand_bplcon1(bplcon1_denise);
	expand_bplcon2(bplcon2_denise);
	expand_bplcon3(bplcon3_denise);
	expand_bplcon4_spr(bplcon4_denise);
	expand_bplcon4_bm(bplcon4_denise);
	expand_fmode(fmode_denise);
	expand_colmask();
	sethresolution();
}

// COLORxx write
static void update_color(int idx, uae_u16 v, uae_u16 con2, uae_u16 con3)
{
	if (aga_mode) {

		/* writing is disabled when RDRAM=1 */
		if (con2 & 0x0100)
			return;

		int colreg = ((con3 >> 13) & 7) * 32 + idx;
		int r = (v & 0xF00) >> 8;
		int g = (v & 0xF0) >> 4;
		int b = (v & 0xF) >> 0;
		int cr = (denise_colors.color_regs_aga[colreg] >> 16) & 0xFF;
		int cg = (denise_colors.color_regs_aga[colreg] >> 8) & 0xFF;
		int cb = denise_colors.color_regs_aga[colreg] & 0xFF;

		if (con3 & 0x200) {
			cr &= 0xF0; cr |= r;
			cg &= 0xF0; cg |= g;
			cb &= 0xF0; cb |= b;
		} else {
			cr = r + (r << 4);
			cg = g + (g << 4);
			cb = b + (b << 4);
			denise_colors.color_regs_genlock[colreg] = v >> 15;
		}
		uae_u32 cval = (cr << 16) | (cg << 8) | cb;

		denise_colors.color_regs_aga[colreg] = cval;
		denise_colors.acolors[colreg] = getxcolor(cval);
		if (idx < 32) {
			denise_colors.color_regs_ecs[idx] = ((cr >> 4) << 8) | ((cg >> 4) << 4) | (cb >> 4);
		}

		if (!colreg) {
			update_bordercolor();
		}

	} else {

		if (!ecs_denise) {
			v &= 0xfff;
		}
		denise_colors.color_regs_ecs[idx] = v & 0xfff;
		denise_colors.color_regs_genlock[idx] = v >> 15;
		denise_colors.acolors[idx] = getxcolor(v);
		denise_colors.color_regs_aga[idx] = denise_colors.acolors[idx];

		if (!idx) {
			update_bordercolor();
		}

	}
}

static void hstart_new(void)
{
	// inside vblank: does not happen
	if (!denise_vblank_active) {
		bpl1dat_trigger = false;
		sprites_hidden2 = bordersprite ? 0 : 3;
		if (denise_hdiw) {
			sprites_hidden2 &= ~1;
		}
		sprites_hidden = sprites_hidden2;
		bplshiftcnt[0] = bplshiftcnt[1] = 0;
		last_bpl_pix = 0;
		setlasthamcolor();
#ifdef DEBUGGER
		if (debug_dma) {
			record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_BPL1DAT_HDIW, false);
		}
#endif
	}
}

static void do_exthblankon_ecs(void)
{
	// ECS Denise CSYNC programmed HBLANK
	if (!denise_blank_active2 && denise_csync_blanken2) {
		hstart_new();
	}
	denise_blank_active2 = denise_csync_blanken2;
	if (extblank != denise_csync_blanken2) {
		extblank = denise_csync_blanken2;
		if (!extblank) {
			copy_strlong();
			memset(dtbuf, 0, sizeof(dtbuf));
		}
		if (extblank) {
			hbstrt_offset = internal_pixel_cnt;
		} else {
			hbstop_offset = internal_pixel_cnt;
		}
	}
	if (delayed_sprite_vblank_ecs > 0 && denise_blank_active2) {
		denise_sprite_blank_active = true;
		delayed_sprite_vblank_ecs = 0;
	} else if (delayed_sprite_vblank_ecs < 0 && denise_blank_active2) {
		denise_sprite_blank_active = false;
		delayed_sprite_vblank_ecs = 0;
	} else {
		denise_sprite_blank_active = false;
	}
	denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
}

static void do_exthblankon_aga(void)
{
	// AGA programmed HBLANK
	denise_blank_active2 = denise_phblank || denise_pvblank;
	denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
}

// BPL1DAT allows sprites 1 lores pixel before bitplanes
static void bpl1dat_enable_sprites(void)
{
	// A1000/OCS Denise: BPL1DAT re-closes after 0.5 CCK if BURST is active.
	if (ecs_denise || !denise_burst) {
		sprites_hidden2 &= ~2;
		if (denise_hdiw) {
			sprites_hidden2 &= ~1;
		}
	}
}
static void bpl1dat_enable_bpls(void)
{
	// A1000/OCS Denise: BPL1DAT re-closes after 0.5 CCK if BURST is active.
	// This is normally invisible because BURST is active only inside HBLANK.
	// VHPOSW tricks can make it visible.
	if (!ecs_denise && denise_burst) {
		bpl1dat_unalign = -1;
		bpl1dat_trigger = true;
		sprites_hidden2 |= 2;
	}
	if (ecs_denise || !denise_burst) {
		bpl1dat_trigger = true;
#ifdef DEBUGGER
		if (debug_dma) {
			record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_BPL1DAT_HDIW, true);
		}
#endif
	}
}

// bpl1dat write -> copy all bplxdats to internal registers
// (must copy all, not just current plane count because if planecount
// is decreased mid line, old higher planes must be still shifted out)
static void bpldat_docopy(void)
{
	if (aga_mode) {
		bplxdat2_64[0] = bplxdat_64[0];
		bplxdat2_64[1] = bplxdat_64[1];
		bplxdat2_64[2] = bplxdat_64[2];
		bplxdat2_64[3] = bplxdat_64[3];
		bplxdat2_64[4] = bplxdat_64[4];
		bplxdat2_64[5] = bplxdat_64[5];
		bplxdat2_64[6] = bplxdat_64[6];
		bplxdat2_64[7] = bplxdat_64[7];
	} else {
		bplxdat2[0] = bplxdat[0];
		bplxdat2[1] = bplxdat[1];
		bplxdat2[2] = bplxdat[2];
		bplxdat2[3] = bplxdat[3];
		bplxdat2[4] = bplxdat[4];
		bplxdat2[5] = bplxdat[5];
	}

	bpldat_copy[0] = true;
	bpldat_copy[1] = true;

	if (bpl1dat_trigger_offset < 0) {
		bpl1dat_trigger_offset = internal_pixel_cnt;
	}

#ifdef AMIBERRY
	{
		// The shifters load this word at the first BPLCON1 comparator match
		// after the copy and output it from the next lores tick on, exactly as
		// draw_denise_bitplane_line_fast() places it.
		int delay[2];
		for (int i = 0; i < 2; i++) {
			if (aga_mode) {
				const int pos = (denise_hcounter_cmp << 2) & bplcon1_shift_mask_full;
				delay[i] = (bplcon1_shift_full_masked[i] - pos) & bplcon1_shift_mask_full;
			} else {
				const int pos = denise_hcounter_cmp & bplcon1_shift_mask;
				delay[i] = ((bplcon1_shift[i] - pos) & bplcon1_shift_mask) << 2;
			}
		}
		const int start = internal_pixel_cnt + (1 << RES_MAX);
		const int word = fetchmode_size_denise << (RES_MAX - denise_res);
		track_autoscale_picture_span(start + std::min(delay[0], delay[1]),
			start + std::max(delay[0], delay[1]) + word);
	}
#endif

	if (debug_bpl_mask != 0xff) {
		for (int i = 0; i < MAX_PLANES; i++) {
			if (!(debug_bpl_mask & (1 << i))) {
				bplxdat2[i] = 0;
				bplxdat2_64[i] = 0;
			}
		}
	}
}

static void expand_drga_early2x(struct denise_rga *rd)
{
	if (!aga_mode) {
		return;
	}

	switch (rd->rga)
	{
		// BPLCON4 sprite
		case 0x10c:
		expand_bplcon4_spr(rd->v);
		break;

		// SPRxDATA/SPRxDATB
		case 0x144: case 0x146:
		case 0x14c: case 0x14e:
		case 0x154: case 0x156:
		case 0x15c: case 0x15e:
		case 0x164: case 0x166:
		case 0x16c: case 0x16e:
		case 0x174: case 0x176:
		case 0x17c: case 0x17e:
		{
			spr_unalign_reg[1] = rd->rga;
			spr_unalign_val64[1] = rd->v64;
		}
		break;
	}
}

static void expand_drga_early(struct denise_rga *rd)
{
	if (rd->rga >= 0x180 && rd->rga < 0x180 + 32 * 2) {
		int idx = (rd->rga - 0x180) / 2;
		if (aga_delayed_color_idx >= 0) {
			update_color(aga_delayed_color_idx, aga_delayed_color_val, aga_delayed_color_con2, aga_delayed_color_con3);
			aga_delayed_color_idx = -1;
		}
		if (aga_mode && (currprefs.gfx_overscanmode >= OVERSCANMODE_ULTRA || !denise_vblank_active)) {
			// AGA color changes are 1 hires pixel delayed
			aga_delayed_color_idx = idx;
			aga_delayed_color_val = rd->v;
			aga_delayed_color_con2 = bplcon2_denise;
			aga_delayed_color_con3 = bplcon3_denise;
			aga_unalign0++;
		} else {
			update_color(idx, rd->v, bplcon2_denise, bplcon3_denise);
		}
	}

	switch (rd->rga)
	{
		// SPRxPOS/SPRxCTL
		case 0x140: case 0x142:
		case 0x148: case 0x14a:
		case 0x150: case 0x152:
		case 0x158: case 0x15a:
		case 0x160: case 0x162:
		case 0x168: case 0x16a:
		case 0x170: case 0x172:
		case 0x178: case 0x17a:
			spr_unalign_reg[0] = rd->rga;
			spr_unalign_val[0] = rd->v;
			break;

		// SPRxDATA/SPRxDATB
		case 0x144: case 0x146:
		case 0x14c: case 0x14e:
		case 0x154: case 0x156:
		case 0x15c: case 0x15e:
		case 0x164: case 0x166:
		case 0x16c: case 0x16e:
		case 0x174: case 0x176:
		case 0x17c: case 0x17e:
		{
			int sreg = rd->rga - 0x140;
			if (!aga_mode) {
				sprwrite(sreg, rd->v);
			} else {
				sprwrite_64_cck_aligned(sreg, rd->v64);
				struct denise_spr *s = &dspr[sreg / 8];
				if (sreg & 2) {
					s->datab64_delayed = rd->v64;
				} else {
					s->dataa64_delayed = rd->v64;
				}
			}
		}
		break;

		case 0x100:
		expand_bplcon0_early(rd->v);
		break;

		case 0x10c:
		expand_bplcon4_bm(rd->v);
		break;

		// BPL1DAT sprite enable is 2 lores pixels earlier
		// BPL1DAT bitplane enable is 1 lores pixel earlier (AGA has extra 1 hires pixel)
		case 0x110:
		bpl1dat_enable_sprites();
		if (!bpl1dat_trigger) {
			// need 1 lores pixel delay
			// skip delay if DIW is not open
			if (!denise_hdiw) {
				bpl1dat_enable_bpls();
			} else {
				bpl1dat_unalign = 1;
				aga_unalign0 += 2;
				aga_unalign1 += 2;
			}
		}
		denise_vsync_bpl_detect = false;
		break;

		case 0x1fc:
		if (rd->v != delayed_fmode) {
			delayed_fmode = rd->v;
			aga_unalign1++;
		}
		break;
	}

}

static void expand_drga_blanken(struct denise_rga *rd)
{
	if (rd->flags) {
		if (rd->flags & DENISE_RGA_FLAG_BLANKEN_CSYNC) {
			// + 0.5CCK extra delay
			if (rd->flags & DENISE_RGA_FLAG_BLANKEN_CSYNC_ON) {
				if (!denise_csync_blanken) {
					memset(dtbuf, 0, sizeof(dtbuf));
				}
				denise_csync_blanken = true;
			} else {
				denise_csync_blanken = false;
			}
		}
	}
}

bool denise_is_vb(void)
{
	if (exthblankon_aga) {
		if (delayed_pvblank_aga > 0) {
			return true;
		} else if (delayed_pvblank_aga < 0) {
			return false;
		}
	} else {
		if (delayed_vblank_ecs > 0) {
			return true;
		} else if (delayed_vblank_ecs < 0) {
			return false;
		}
	}
	return denise_vblank;
}

static void handle_strobes(struct denise_rga *rd)
{
	if (ecs_denise) {

		if (rd->rga == 0x03c && previous_strobe != 0x03c) {
			delayed_vblank_ecs = -1;
			delayed_pvblank_aga = -1;
			delayed_sprite_vblank_ecs = -1;
		} else if (rd->rga != 0x03c && previous_strobe == 0x03c) {
			delayed_vblank_ecs = 1;
			delayed_pvblank_aga = 1;
			delayed_sprite_vblank_ecs = 1;
		}

		denise_hcounter_new = 1 * 2;

	} else {

		if (rd->rga == 0x03c && previous_strobe != 0x03c) {
			if (denise_vblank) {
				denise_vblank_ocs_prev = true;
			}
			denise_vblank = false;
#ifdef DEBUGGER
			if (debug_dma) {
				record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_VB, false);
			}
#endif
		} else if (rd->rga == 0x038 && previous_strobe != 0x038) {
			if (!denise_vblank) {
				denise_vblank_ocs_prev = true;
			}
			denise_vblank = true;
#ifdef DEBUGGER
			if (debug_dma) {
				record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_VB, true);
			}
#endif
		}
		denise_vblank_active = denise_vblank;
		denise_blank_active2 = denise_hblank_active || denise_vblank_active;
		denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
		// OCS Denise hcounter only resets if STRHOR or STRVBL.
		// STREQU does not reset it. 9-bit counter is free-running.
		if (rd->rga == 0x03a || rd->rga == 0x03c) {
			denise_hcounter_new = 1 * 2;
		}
	}
	if (rd->rga == 0x03c && previous_strobe != 0x03c) {
		linear_denise_vbstrt = this_line->linear_vpos;
	} else if (rd->rga != 0x03c && previous_strobe == 0x03c) {
		linear_denise_vbstop = this_line->linear_vpos;
		denise_visible_lines++;
		denise_visible_lines_counted = denise_visible_lines;
		denise_visible_lines = 0;
	}
	if (rd->rga == 0x03c && previous_strobe == 0x03c) {
		denise_visible_lines++;
	}
	previous_strobe = rd->rga;
	linear_denise_strobe_offset = rd->v * 8;
	denise_strobe_offset = internal_pixel_cnt;
	reset_strlong();
	spr_nearest();
}

static void expand_drga(struct denise_rga *rd)
{
	if (rd->flags) {
		if (rd->flags & DENISE_RGA_FLAG_SYNC) {
			bool hs = denise_hsync;
			denise_csync = (rd->flags & DENISE_RGA_FLAG_CSYNC) != 0;
			denise_vsync = (rd->flags & DENISE_RGA_FLAG_VSYNC) != 0;
			denise_hsync = (rd->flags & DENISE_RGA_FLAG_HSYNC) != 0;
			if (!hs && denise_hsync) {
				denise_hsync_offset = internal_pixel_cnt;
			}
		}
		if (rd->flags & DENISE_RGA_FLAG_LOL) {
			agnus_lol = (rd->flags & DENISE_RGA_FLAG_LOL_ON) != 0;
			if (no_denise_lol) {
				int add = 1 << hresolution;
				if (denise_strlong_seen) {
					agnus_lol = false;
					denise_lol_shift_enable = true;
					denise_lol_shift_prev = add;
				} else {
					agnus_lol = false;
					denise_lol_shift_enable = false;
					denise_lol_shift_prev = add;
				}
			} else {
				if (!agnus_lol && (!denise_lol_shift_prev || denise_lol_shift_enable)) {
					int add = 1 << hresolution;
					if (buf1 && buf1 < (uae_u32*)xlinebuffer_end) {
						buf1 += add;
						if (buf2) {
							buf2 += add;
						}
						if (gbuf) {
							gbuf += add;
						}
						buf_d += add;
					}
					denise_lol_shift_prev = add;
					denise_lol_shift_enable = true;
				} else if (agnus_lol && denise_lol_shift_prev > 0) {
					if (buf1 && buf1 > (uae_u32*)xlinebuffer_start) {
						buf1 -= denise_lol_shift_prev;
						if (buf2) {
							buf2 -= denise_lol_shift_prev;
						}
						if (gbuf) {
							gbuf -= denise_lol_shift_prev;
						}
						buf_d -= denise_lol_shift_prev;
					}
					denise_lol_shift_prev = 0;
					denise_lol_shift_enable = true;
				}
			}
		}
	}

	switch (rd->rga)
	{
		case 0x02c:
		denise_hcounter_new = (rd->v & 0xff) * 2;
		spr_nearest();
		break;
		case 0x038: // STREQU
		case 0x03a: // STRVBL
		case 0x03c: // STRHOR
		handle_strobes(rd);
		break;
		case 0x03e: // STRLONG
		set_strlong();
		break;
		case 0x110:
		if (aga_mode) {
			bplxdat_64[0] = rd->v64;
		} else {
			bplxdat[0] = rd->v;
		}
		bpldat_docopy();
		if (bpldat_fmode != denise_bplfmode) {
			bpldat_fmode = denise_bplfmode;
			update_fmode();
			select_lts();
		}
		break;
		case 0x112:
		case 0x114:
		case 0x116:
		case 0x118:
		case 0x11a:
		case 0x11c:
		case 0x11e:
		{
			int num = (rd->rga - 0x110) / 2;
			if (aga_mode) {
				bplxdat_64[num] = rd->v64;
			} else {
				bplxdat[num] = rd->v;
			}
		}
		break;

		// SPRxDATA ARM
		case 0x144:
		case 0x14c:
		case 0x154:
		case 0x15c:
		case 0x164:
		case 0x16c:
		case 0x174:
		case 0x17c:
		{
			// SPRxDATA arming sprite is CCK aligned. SPRxDATx sprite pattern data write is 0.5 CCK faster.
			int sreg = rd->rga - 0x140;
			sprwrite_data_arm(sreg, rd->v);
		}
		break;

		case 0x100:
		expand_bplcon0(rd->v);
		break;
		case 0x102:
		expand_bplcon1(rd->v);
		break;
		case 0x104:
		expand_bplcon2(rd->v);
		break;
		case 0x106:
		expand_bplcon3(rd->v);
		break;
		case 0x08e:
		denise_diwstrt = rd->v;
		diwhigh_written = false;
		calchdiw();
		break;
		case 0x090:
		denise_diwstop = rd->v;
		diwhigh_written = false;
		calchdiw();
		break;
		case 0x1e4:
		if (rd->v != denise_diwhigh2 || rd->v != denise_diwhigh || !diwhigh_written) {
			// ecs denise superhires check is a hack until lts_unaligned_ecs_shres() is implemented
			if (!aga_mode && hresolution < RES_SUPERHIRES) {
				reswitch_unalign++;
				denise_diwhigh2 = rd->v;
			} else {
				denise_diwhigh = rd->v;
				diwhigh_written = true;
				calchdiw();
			}
		}
		break;
		case 0x098:
		expand_clxcon(rd->v);
		break;
		case 0x10e:
		expand_clxcon2(rd->v);
		break;
		case 0x1c4:
		hbstrt_denise_reg = rd->v;
		update_hblank();
		break;
		case 0x1c6:
		hbstop_denise_reg = rd->v;
		update_hblank();
		break;

	}
}

static NOINLINE void flush_fast_rga_pending(uae_u32 linecnt, int rp)
{
	// extract fast CPU RGA pipeline
	while (rga_denise_fast_write.load(std::memory_order_acquire) != rp) {
		struct denise_rga *rd = &rga_denise_fast[rp];
		// Any RGA queued accesses must be processed first
		if (linecnt <= rd->line) {
			break;
		}
		expand_drga_early2x(rd);
		expand_drga_early(rd);
		flush_sprite_writes();
		expand_drga(rd);
		rp++;
		rp &= DENISE_RGA_SLOT_FAST_TOTAL - 1;
		rga_denise_fast_read.store(rp, std::memory_order_release);
	}
}

static void flush_fast_rga(uae_u32 linecnt)
{
	const int rp = rga_denise_fast_read.load(std::memory_order_relaxed);
	if (rga_denise_fast_write.load(std::memory_order_acquire) != rp) {
		flush_fast_rga_pending(linecnt, rp);
	}
}

static void do_aga_unaligned0(void)
{
	if (aga_delayed_color_idx >= 0) {
		update_color(aga_delayed_color_idx, aga_delayed_color_val, aga_delayed_color_con2, aga_delayed_color_con3);
		aga_delayed_color_idx = -1;
	}
	bplmode = bplmode_new;
#if 0
	if (bplcon0_res_unalign) {
		expand_bplcon0_unaligned();
	}
#endif
}

static void do_aga_unaligned1(int cnt)
{
	bplcon4_denise_xor_val = bplcon4_denise_xor_val2;
	sbasecol[0] = sbasecol2[0];
	sbasecol[1] = sbasecol2[1];

	if (bpl1dat_unalign > 0) {
		bpl1dat_enable_bpls();
		bpl1dat_unalign = 0;
	}

	if (spr_unalign_reg[1]) {
		int sreg = spr_unalign_reg[1] - 0x140;
		sprwrite_64(sreg, spr_unalign_val64[1]);
		spr_unalign_reg[1] = 0;
	}
	if (spr_unalign_reg[0]) {
		int sreg = spr_unalign_reg[0] - 0x140;
		if (cnt >= 0) {
			matchsprites2_aga(cnt);
		}
		sprwrite(sreg, spr_unalign_val[0]);
		spr_unalign_reg[0] = 0;
	}

	if (delayed_fmode != fmode_denise) {
		expand_fmode(delayed_fmode);
	}
}

static void do_ecs_unaligned(void)
{
	// DIWHIGH has extra 0.5 CCK delay
	if (denise_diwhigh2 >= 0) {
		denise_diwhigh = denise_diwhigh2;
		denise_diwhigh2 = -1;
		diwhigh_written = true;
		calchdiw();
	}
}
static void do_ecs_unaligned1(void)
{
	if (bpl1dat_unalign > 0) {
		bpl1dat_enable_bpls();
		bpl1dat_unalign = 0;
	} else if (bpl1dat_unalign < 0) {
		bpl1dat_trigger = false;
		bpl1dat_unalign = 0;
	}
}

static void denise_update_reg(uae_u16 reg, uae_u64 v, uae_u32 linecnt)
{
	// makes sure fast queue is flushed first
	flush_fast_rga(linecnt);

	struct denise_rga dr = { 0 };
	dr.rga = reg;
	dr.v64 = v;
	expand_drga_early2x(&dr);
	expand_drga_early(&dr);
	flush_sprite_writes();
	expand_drga(&dr);
	// handle all queued writes immediately
	update_bplcon1();
	if (aga_mode) {
		do_aga_unaligned0();
		do_aga_unaligned1(-1);
	} else {
		do_ecs_unaligned1();
		do_ecs_unaligned();
	}
	aga_unalign0 = 0;
	aga_unalign1 = 0;
	reswitch_unalign = 0;
	check_lts_request();
}

// AGA HAM
static uae_u32 decode_ham_pixel_aga_fast(uint8_t pw, int planes, uae_u8 bxor, uae_u32 *colors_aga)
{
	if (planes >= 7) { /* AGA mode HAM8 */
		int pv = pw ^ bxor;
		int pc = pv >> 2;
		switch (pv & 0x3)
		{
			case 0x0: ham_lastcolor = colors_aga[pc]; break;
			case 0x1: ham_lastcolor &= 0xFFFF03; ham_lastcolor |= (pw & 0xFC); break;
			case 0x2: ham_lastcolor &= 0x03FFFF; ham_lastcolor |= (pw & 0xFC) << 16; break;
			case 0x3: ham_lastcolor &= 0xFF03FF; ham_lastcolor |= (pw & 0xFC) << 8; break;
		}
	} else { /* AGA mode HAM6 */
		int pv = pw ^ bxor;
		uae_u32 pc = ((pw & 0xf) << 0) | ((pw & 0xf) << 4);
		switch (pv & 0x30)
		{
			case 0x00: ham_lastcolor = colors_aga[pv & 0x0f]; break;
			case 0x10: ham_lastcolor &= 0xFFFF00; ham_lastcolor |= pc << 0; break;
			case 0x20: ham_lastcolor &= 0x00FFFF; ham_lastcolor |= pc << 16; break;
			case 0x30: ham_lastcolor &= 0xFF00FF; ham_lastcolor |= pc << 8; break;
		}
	}
	return CONVERT_RGB(ham_lastcolor);
}

// OCS/ECS HAM
static uae_u32 decode_ham_pixel_fast(uint8_t pv, uae_u16 *colors_ocs)
{
	/* OCS/ECS mode HAM6 */
	switch (pv & 0x30)
	{
		case 0x00: ham_lastcolor = colors_ocs[pv]; break;
		case 0x10: ham_lastcolor &= 0xFF0; ham_lastcolor |= (pv & 0xF); break;
		case 0x20: ham_lastcolor &= 0x0FF; ham_lastcolor |= (pv & 0xF) << 8; break;
		case 0x30: ham_lastcolor &= 0xF0F; ham_lastcolor |= (pv & 0xF) << 4; break;
	}
	return xcolors[ham_lastcolor];
}

// AGA HAM
static uae_u32 decode_ham_pixel_aga(uint8_t pw)
{
	if (denise_planes >= 7) { /* AGA mode HAM8 */
		int pv = pw ^ bplcon4_denise_xor_val;
		int pc = pv >> 2;
		switch (pv & 0x3)
		{
			case 0x0: ham_lastcolor = denise_colors.color_regs_aga[pc]; break;
			case 0x1: ham_lastcolor &= 0xFFFF03; ham_lastcolor |= (pw & 0xFC); break;
			case 0x2: ham_lastcolor &= 0x03FFFF; ham_lastcolor |= (pw & 0xFC) << 16; break;
			case 0x3: ham_lastcolor &= 0xFF03FF; ham_lastcolor |= (pw & 0xFC) << 8; break;
		}
	} else { /* AGA mode HAM6 */
		int pv = pw ^ bplcon4_denise_xor_val;
		uae_u32 pc = ((pw & 0xf) << 0) | ((pw & 0xf) << 4);
		switch (pv & 0x30)
		{
			case 0x00: ham_lastcolor = denise_colors.color_regs_aga[pv & 0x0f]; break;
			case 0x10: ham_lastcolor &= 0xFFFF00; ham_lastcolor |= pc << 0; break;
			case 0x20: ham_lastcolor &= 0x00FFFF; ham_lastcolor |= pc << 16; break;
			case 0x30: ham_lastcolor &= 0xFF00FF; ham_lastcolor |= pc << 8; break;
		}
	}
	return CONVERT_RGB(ham_lastcolor);
}

// OCS/ECS HAM
static uae_u32 decode_ham_pixel(uint8_t pv)
{
	if (!bpldualpf) {
		/* OCS/ECS mode HAM6 */
		switch (pv & 0x30)
		{
			case 0x00: ham_lastcolor = denise_colors.color_regs_ecs[pv]; break;
			case 0x10: ham_lastcolor &= 0xFF0; ham_lastcolor |= (pv & 0xF); break;
			case 0x20: ham_lastcolor &= 0x0FF; ham_lastcolor |= (pv & 0xF) << 8; break;
			case 0x30: ham_lastcolor &= 0xF0F; ham_lastcolor |= (pv & 0xF) << 4; break;
		}
	} else {
		/* OCS/ECS mode HAM6 + DPF */
		int *lookup = bpldualpfpri ? dblpf_ind2 : dblpf_ind1;
		int idx = lookup[pv];
		switch (pv & 0x30)
		{
			case 0x00: ham_lastcolor = denise_colors.color_regs_ecs[idx]; break;
			case 0x10: ham_lastcolor &= 0xFF0; ham_lastcolor |= (idx & 0xF); break;
			case 0x20: ham_lastcolor &= 0x0FF; ham_lastcolor |= (idx & 0xF) << 8; break;
			case 0x30: ham_lastcolor &= 0xF0F; ham_lastcolor |= (idx & 0xF) << 4; break;
		}
	}
	return p_xcolors[ham_lastcolor];
}

static uint8_t decode_denise_specials(uint8_t pix)
{
	if (decode_specials == 1) {
		// Emulate OCS/ECS only undocumented "SWIV" hardware feature:
		// PF2 >= 5 and bit in plane 5 set: other planes are ignored in color selection.
		if (pix & 0x10) {
			pix = 0x10;
		}
	} else if (decode_specials == 2) {
		// If PFx is invalid (>=5), matching playfield's color becomes transparent
		// (COLOR00). Priorities keep working normally: "transparent" playfield
		// will still hide lower priority playfield behind it.
		// Logo in Running man / Scoopex
		uae_u8 mask1 = 0x01 | 0x04 | 0x10;
		uae_u8 mask2 = 0x02 | 0x08 | 0x20;
		if (plf1pri >= 5 && (pix & mask1)) {
			pix |= 0x40;
		}
		if (plf2pri >= 5 && (pix & mask2)) {
			pix |= 0x80;
		}
	}
	return pix;
}

static uae_u32 decode_pixel_aga(uint8_t pix)
{
	switch (bplmode)
	{
		default:
		return denise_colors.acolors[pix ^ bplcon4_denise_xor_val];
		case CMODE_DUALPF:
		{
			uae_u8 val = dpf_lookup_aga[pix];
			val ^= bplcon4_denise_xor_val;
			return denise_colors.acolors[val];
		}
		case CMODE_EXTRAHB:
		{
			pix ^= bplcon4_denise_xor_val;
			if (pix & 0x20) {
				uae_u32 v = (denise_colors.color_regs_aga[pix & 0x1f] >> 1) & 0x7f7f7f;
				return CONVERT_RGB(v);
			} else {
				return denise_colors.acolors[pix];
			}
		}
		case CMODE_HAM:
		{
			return decode_ham_pixel_aga(pix);
		}
		case CMODE_EXTRAHB_ECS_KILLEHB:
		{
			pix ^= bplcon4_denise_xor_val;
			return denise_colors.acolors[pix & 31];
		}
	}
}

static uae_u32 decode_pixel(uint8_t pix)
{
	switch (bplmode)
	{
		default:
		return denise_colors.acolors[pix];
		case CMODE_DUALPF:
		{
			uae_u8 val = dpf_lookup[pix];
			return denise_colors.acolors[val];
		}
		case CMODE_EXTRAHB:
		{
			pix &= bplehb_mask;
			if (pix <= 31) {
				return denise_colors.acolors[pix];
			} else {
				return p_xcolors[(denise_colors.color_regs_ecs[pix - 32] >> 1) & 0x777];
			}
		}
		case CMODE_HAM:
		{
			return decode_ham_pixel(pix);
		}
	}
}

static void denise_collide_sprites(uae_u8 apixel, uae_u32 vs)
{
	uae_u8 c = vs >> 16;
	uae_u16 v = (uae_u16)vs;
	if (currprefs.collision_level) {
		// Sprite to sprite collisiomns
		clxdat |= sprcoltable[c & sprcolmask];
		// Sprite to bitplane collisions
		if ((c & sprcolmask) && currprefs.collision_level > 1) {
			if (bpldualpf) {
				if ((apixel & clxcon_bpl_enable_aa) == clxcon_bpl_match_aa) {
					clxdat |= sprbplcoltable[c & sprcolmask] << 4;
				}
				if ((apixel & clxcon_bpl_enable_55) == clxcon_bpl_match_55) {
					clxdat |= sprbplcoltable[c & sprcolmask] << 0;
				}
			} else {
				if ((apixel & clxcon_bpl_enable_aa) == clxcon_bpl_match_aa) {
					clxdat |= sprbplcoltable[c & sprcolmask] << 4;
					if ((apixel & clxcon_bpl_enable_55) == clxcon_bpl_match_55) {
						clxdat |= sprbplcoltable[c & sprcolmask] << 0;
					}
				}
			}
		}
	}
}

// The sprite colour of one pixel (0 = none), playfield priority applied
static uae_u8 denise_sprite_colour(uae_u8 apixel, uae_u32 vs)
{
	uae_u16 v = (uae_u16)vs;
#ifdef AMIBERRY
	// Host Only keeps chipset sprite 0 available for collision and cursor
	// extraction, but removes it from the rendered Denise output.
	v &= magic_sprite_mask;
#endif
	int *shift_lookup = bpldualpf ? (bpldualpfpri ? dblpf_ms2 : dblpf_ms1) : dblpf_ms;
	int maskshift, plfmask;
	maskshift = shift_lookup[apixel];
	// The value in the shift lookup table is _half_ the shift count we
	// need. This is because we can't shift 32 bits at once (undefined
	// behaviour in C)
	plfmask = (plf_sprite_mask >> maskshift) >> maskshift;
	v &= ~plfmask;
	v &= debug_sprite_mask;
	if (v) {
		int vlo, vhi, col;
		int v1 = v & 255;
		// OFFS determines the sprite pair with the highest priority that has
		// any bits set.  E.g. if we have 0xFF00 in the buffer, we have sprite
		// pairs 01 and 23 cleared, and pairs 45 and 67 set, so OFFS will
		// have a value of 4.
		// 2 * OFFS is the bit number in V of the sprite pair, and it also
		// happens to be the color offset for that pair. 
		int offs;
		if (v1 == 0)
			offs = 4 + sprite_offs[v >> 8];
		else
			offs = sprite_offs[v1];
		v >>= offs * 2;
		v &= 15;
		if (dspr[offs].attached) {
			col = v;
			if (aga_mode)
				col += sbasecol[1];
			else
				col += 16;
		} else {
			// This sequence computes the correct color value.  We have to select
			// either the lower-numbered or the higher-numbered sprite in the pair.
			// We have to select the high one if the low one has all bits zero.
			// If the lower-numbered sprite has any bits nonzero, (VLO - 1) is in
			// the range of 0..2, and with the mask and shift, VHI will be zero.
			// If the lower-numbered sprite is zero, (VLO - 1) is a mask of
			// 0xFFFFFFFF, and we select the bits of the higher numbered sprite
			// in VHI.
			// This is _probably_ more efficient than doing it with branches.
			vlo = v & 3;
			vhi = (v & (vlo - 1)) >> 2;
			col = (vlo | vhi);
			if (aga_mode) {
				if (vhi > 0)
					col += sbasecol[1];
				else
					col += sbasecol[0];
			} else {
				col += 16;
			}
			col += offs * 2;
		}
		return col;
	}
	return 0;
}

static uae_u8 denise_render_sprites_ecs(uae_u8 apixel, uae_u8 apixelc, uae_u32 vs)
{
	if (currprefs.collision_level) {
		denise_collide_sprites(apixelc, vs);
	}
#ifdef AMIBERRY
	// Visible pixel of sprites 1-7 (sprite 0 is the pointer): picture data
	// even where no bitplane word was fetched.
	if (vs & (0xfe << 16)) {
		track_autoscale_picture_span(internal_pixel_cnt, internal_pixel_cnt + (1 << hresolution_inv));
	}
#endif
	return denise_sprite_colour(apixel, vs);
}
static inline void denise_track_sprites_aga(uae_u32 vs, int position)
{
#ifdef AMIBERRY
	// Visible pixel of sprites 1-7 (sprite 0 is the pointer): picture data
	// even where no bitplane word was fetched.
	if (vs & (0xfe << 16)) {
		track_autoscale_picture_span(position, position + (1 << hresolution_inv));
	}
#endif
}

static uae_u8 denise_render_sprites_aga(uae_u8 apixel, uae_u32 vs)
{
	if (currprefs.collision_level) {
		denise_collide_sprites(apixel, vs);
	}
	denise_track_sprites_aga(vs, internal_pixel_cnt);
	return denise_sprite_colour(apixel, vs);
}

static void autoscale_sprites(int position)
{
#if AUTOSCALE_SPRITES
#ifdef AMIBERRY
	const bool horizontal_covered = position >= autoscale_sprite_cached_firstpixel &&
		position <= autoscale_sprite_cached_lastpixel;
#else
	constexpr bool horizontal_covered = false;
#endif
	if (!horizontal_covered) {
		if (diwfirstword_total > position && position > (48 << RES_MAX)) {
			diwfirstword_total = position;
#ifdef AMIBERRY
			autoscale_sprite_left_edge = true;
#endif
		}
		if (diwlastword_total < position && position < (448 << RES_MAX)) {
			diwlastword_total = position;
#ifdef AMIBERRY
			autoscale_sprite_right_edge = true;
#endif
		}
	}
	if (this_line->linear_vpos < plffirstline_total) {
		plffirstline_total = this_line->linear_vpos;
	}
	if (this_line->linear_vpos > plflastline_total) {
		plflastline_total = this_line->linear_vpos;
	}
#ifdef AMIBERRY
	if (!horizontal_covered) {
		track_autoscale_picture_span(position - (1 << RES_MAX), position + (1 << RES_MAX));
		// HB may replace a zero DIW end with a negative position. Once positive,
		// both horizontal intervals only expand until the picture reset.
		if (diwlastword_total > 0) {
			// Picture bounds expand from 30000/0, so these offsets cannot overflow.
			autoscale_sprite_cached_firstpixel = std::max(diwfirstword_total,
				autoscale_picture_firstpixel + (1 << RES_MAX));
			autoscale_sprite_cached_lastpixel = std::min(diwlastword_total,
				autoscale_picture_lastpixel - (1 << RES_MAX));
		}
	}
#endif
#endif
}

#ifdef AMIBERRY
static void track_autoscale_sprite_zero(int position)
{
#if AUTOSCALE_SPRITES
	// Sprite 0 remains excluded from autoscale_sprites(), but native AutoCrop
	// needs its would-be edge to distinguish pointer motion from raster content.
	if (position > (48 << RES_MAX) && position < (448 << RES_MAX)) {
		autoscale_sprite_zero_firstword = std::min(autoscale_sprite_zero_firstword, position);
		autoscale_sprite_zero_lastword = std::max(autoscale_sprite_zero_lastword, position);
	}
#endif
}

static inline bool sprite_zero_has_crop_data(uae_u64 a, uae_u64 b)
{
	const uae_u32 render_mask = magic_sprite_mask & debug_sprite_mask;
	return ((render_mask & 1) && a) || ((render_mask & 2) && b);
}
#endif

static uae_u8 filter_pixel_genlock(uae_u8 p1, uae_u8 p2)
{
	return p1 | p2;
}

static uae_u32 filter_pixel(uae_u32 p1, uae_u32 p2)
{
	uae_u32 v = 0;
	v |= ((((p1 >> 16) & 0xff) + ((p2 >> 16) & 0xff)) / 2) << 16;
	v |= ((((p1 >> 8) & 0xff) + ((p2 >> 8) & 0xff)) / 2) << 8;
	v |= ((((p1 >> 0) & 0xff) + ((p2 >> 0) & 0xff)) / 2) << 0;
	return v;
}

static uae_u8 denise_sprite_colour_ecsshres(uae_u8 apixel, uae_u32 vs, bool *attached)
{
	uae_u16 v = (uae_u16)vs;
	int *shift_lookup = 0 ? (bpldualpfpri ? dblpf_ms2 : dblpf_ms1) : dblpf_ms;
	int maskshift, plfmask;
	maskshift = shift_lookup[apixel];
	plfmask = (plf_sprite_mask >> maskshift) >> maskshift;
	v &= ~plfmask;
	v &= debug_sprite_mask;
	// ECS Denise + superhires: sprites 4 to 7 are not drawn
	v &= (debug_sprite_mask & 0x80010000) ? 0xffff : 0x00ff;
	if (v) {
		int v1 = v & 255;
		int offs;
		if (v1 == 0) {
			offs = 4 + sprite_offs[v >> 8];
		} else {
			offs = sprite_offs[v1];
		}
		v >>= offs * 2;
		if (!(offs & 1) && dspr[offs].attached) {
			*attached = true;
		}
		return v & 15;
	}
	return 0;
}

// sprite data to ecs shres "scrambled" palette
static void denise_ecsshres_pixel_sprite(uae_u8 p0, uae_u8 p1, uae_u8 p2, uae_u8 p3, bool attached,
	uae_u32 *dpix0, uae_u32 *dpix1, uae_u32 *dpix2, uae_u32 *dpix3,
	uae_u8 *gpix0, uae_u8 *gpix1, uae_u8 *gpix2, uae_u8 *gpix3)
{
	int p0x = p0 ? p0 : p1;
	int p1x = p2 ? p2 : p3;
	uae_u16 v;

	if (p0x || p1x) {
		int e1 = (p0x >> 0) & 3;
		int o1 = (p0x >> 2) & 3;
		int e2 = (p1x >> 0) & 3;
		int o2 = (p1x >> 2) & 3;
		int plane1 = e1 ? e1 : o1;
		if (attached) {
			plane1 |= o1;
		}
		int plane2 = e2 ? e2 : o2;
		int off = (plane2 << 2) + plane1 + 16;
		uae_u16 rgb = denise_colors.color_regs_ecs[off];

		v = (rgb & 0xccc) << 0;
		v |= v >> 2;
		if (p0) {
			*dpix0 = xcolors[v];
			if (gpix0) {
				*gpix0 = (uae_u8)v;
			}
		}
		if (p1 && dpix1) {
			*dpix1 = xcolors[v];
			if (gpix1) {
				*gpix1 = (uae_u8)v;
			}
		}

		v = (rgb & 0x333) << 2;
		v |= v >> 2;
		if (p2) {
			*dpix2 = xcolors[v];
			if (gpix2) {
				*gpix2 = (uae_u8)v;
			}
		}
		if (p3 && dpix3) {
			*dpix3 = xcolors[v];
			if (gpix3) {
				*gpix3 = (uae_u8)v;
			}
		}
	}
}

// bitplane and sprite data to ecs shres "scrambled" palette
static void denise_ecsshres_pixel(uae_u8 pf0, uae_u8 pf1, uae_u8 pf2, uae_u8 pf3, bool bpldone,
	uae_u32 sv0, uae_u32 sv1, uae_u32 *dpix0, uae_u32 *dpix1, uae_u32 *dpix2, uae_u32 *dpix3)
{
#ifdef AMIBERRY
	// Host Only removes chipset sprite 0 from the rendered output (colour and
	// playfield hiding); do_shres_pix() already ran collisions on the full data.
	sv0 &= magic_sprite_mask;
	sv1 &= magic_sprite_mask;
#endif
	bool attached0 = false;
	bool attached1 = false;
	uae_u8 p0 = denise_sprite_colour_ecsshres(pf0, sv0, &attached0);
	uae_u8 p1 = p0;
	if (pf0 != pf1) {
		p1 = denise_sprite_colour_ecsshres(pf1, sv0, &attached0);
	}
	uae_u8 p2 = denise_sprite_colour_ecsshres(pf2, sv1, &attached1);
	uae_u8 p3 = p2;
	if (pf2 != pf3) {
		p3 = denise_sprite_colour_ecsshres(pf3, sv1, &attached1);
	}

	if (bpldone) {
		// Priority hiding below only affects colours: collisions use the raw bitplane data.
		const uae_u8 pf0raw = pf0;
		// really weird sprite/bitplane priority behavior.
		if (sv0) {
			pf0 = pf1 = 0;
		}
		if (sv1) {
			pf0 = pf1 = pf2 = pf3 = 0;
		}

		get_shres_pix(pf0, pf2, dpix0, dpix2);
		if (dpix1) {
			get_shres_pix(pf1, pf3, dpix1, dpix3);
		}

		// only first shres pixel in 4xshres pixel lores block can detect collisions.
		clxdat |= bplcoltable[pf0raw];
	}

	denise_ecsshres_pixel_sprite(p0, p1, p2, p3, attached0 || attached1, dpix0, dpix1, dpix2, dpix3, NULL, NULL, NULL, NULL);
}
// bitplane and sprite data to ecs shres "scrambled" palette
static void denise_ecsshres_pixel_genlock(uae_u8 pf0, uae_u8 pf1, uae_u8 pf2, uae_u8 pf3, bool bpldone,
	uae_u32 sv0, uae_u32 sv1, uae_u32 *dpix0, uae_u32 *dpix1, uae_u32 *dpix2, uae_u32 *dpix3,
	uae_u8 *gpix0, uae_u8 *gpix1, uae_u8 *gpix2, uae_u8 *gpix3)
{
#ifdef AMIBERRY
	// Host Only removes chipset sprite 0 from the rendered output (colour and
	// playfield hiding); do_shres_pix() already ran collisions on the full data.
	sv0 &= magic_sprite_mask;
	sv1 &= magic_sprite_mask;
#endif
	bool attached0 = false;
	bool attached1 = false;
	uae_u8 p0 = denise_sprite_colour_ecsshres(pf0, sv0, &attached0);
	uae_u8 p1 = p0;
	if (pf0 != pf1) {
		p1 = denise_sprite_colour_ecsshres(pf1, sv0, &attached0);
	}
	uae_u8 p2 = denise_sprite_colour_ecsshres(pf2, sv1, &attached1);
	uae_u8 p3 = p2;
	if (pf2 != pf3) {
		p3 = denise_sprite_colour_ecsshres(pf3, sv1, &attached1);
	}

	if (bpldone) {
		// Priority hiding below only affects colours: collisions use the raw bitplane data.
		const uae_u8 pf0raw = pf0;
		// really weird sprite/bitplane priority behavior.
		if (sv0) {
			pf0 = pf1 = 0;
		}
		if (sv1) {
			pf0 = pf1 = pf2 = pf3 = 0;
		}

		get_shres_pix_genlock(pf0, pf2, dpix0, dpix2, gpix0, gpix2);
		if (dpix1) {
			get_shres_pix_genlock(pf1, pf3, dpix1, dpix3, gpix1, gpix3);
		}

		// only first shres pixel in 4xshres pixel lores block can detect collisions.
		clxdat |= bplcoltable[pf0raw];
	}

	denise_ecsshres_pixel_sprite(p0, p1, p2, p3, attached0 || attached1, dpix0, dpix1, dpix2, dpix3, gpix0, gpix1, gpix2, gpix3);
}
// sv0 covers the superhires pixels pf0 and pf1, sv1 covers pf2 and pf3
static void do_shres_pix(uae_u8 pf0, uae_u8 pf1, uae_u8 pf2, uae_u8 pf3, bool bpldone,
	uae_u32 sv0, uae_u32 sv1,
	uae_u32 *dpix0, uae_u32 *dpix1, uae_u32 *dpix2, uae_u32 *dpix3)
{
#ifdef AMIBERRY
	// Sprites 1-3 on an ECS super-hires line (sprite 0 is the pointer): picture
	// data even where no bitplane word was fetched. The caller's four pixels
	// start at internal_pixel_cnt.
	if ((sv0 | sv1) & (0x0e << 16)) {
		track_autoscale_picture_span(internal_pixel_cnt, internal_pixel_cnt + (1 << RES_MAX));
	}
#endif
	// Sprite-playfield collisions see only first shres pixel in 4 pixel lores sized block.
	// Collision bitplane data clocking is always lores based.
	// ECS Denise + superhires: sprites 4 to 7 color selection is disabled but collisions still work normally.
	if (currprefs.collision_level) {
		if (sv0) {
			denise_collide_sprites(pf0, sv0);
		}
	}
	denise_ecsshres_pixel(pf0, pf1, pf2, pf3, bpldone, sv0, sv1, dpix0, dpix1, dpix2, dpix3);
}
static void do_shres_pix_genlock(uae_u8 pf0, uae_u8 pf1, uae_u8 pf2, uae_u8 pf3, bool bpldone,
	uae_u32 sv0, uae_u32 sv1,
	uae_u32 *dpix0, uae_u32 *dpix1, uae_u32 *dpix2, uae_u32 *dpix3,
	uae_u8 *gpix0, uae_u8 *gpix1, uae_u8 *gpix2, uae_u8 *gpix3)
{
#ifdef AMIBERRY
	// Sprites 1-3 on an ECS super-hires line (sprite 0 is the pointer): picture
	// data even where no bitplane word was fetched. The caller's four pixels
	// start at internal_pixel_cnt.
	if ((sv0 | sv1) & (0x0e << 16)) {
		track_autoscale_picture_span(internal_pixel_cnt, internal_pixel_cnt + (1 << RES_MAX));
	}
#endif
	if (currprefs.collision_level) {
		if (sv0) {
			denise_collide_sprites(pf0, sv0);
		}
	}
	denise_ecsshres_pixel_genlock(pf0, pf1, pf2, pf3, bpldone, sv0, sv1, dpix0, dpix1, dpix2, dpix3, gpix0, gpix1, gpix2, gpix3);
}

static void do_shres_pix_fast(uae_u8 pf0, uae_u8 pf1, uae_u8 pf2, uae_u8 pf3,
	uae_u32 *dpix0, uae_u32 *dpix1, uae_u32 *dpix2, uae_u32 *dpix3)
{
	get_shres_pix(pf0, pf2, dpix0, dpix2);
	if (dpix1) {
		get_shres_pix(pf1, pf3, dpix1, dpix3);
	}
	// only first shres pixel in 4xshres pixel lores block can detect collisions.
	clxdat |= bplcoltable[pf0];
}
static void do_shres_pix_fast_genlock(uae_u8 pf0, uae_u8 pf1, uae_u8 pf2, uae_u8 pf3,
	uae_u32 *dpix0, uae_u32 *dpix1, uae_u32 *dpix2, uae_u32 *dpix3,
	uae_u8 *gpix0, uae_u8 *gpix1, uae_u8 *gpix2, uae_u8 *gpix3)
{
	get_shres_pix_genlock(pf0, pf2, dpix0, dpix2, gpix0, gpix2);
	if (dpix1) {
		get_shres_pix_genlock(pf1, pf3, dpix1, dpix3, gpix1, gpix3);
	}
	clxdat |= bplcoltable[pf0];
}

static void spr_disarms(uae_u32 mask)
{
	int num = 0;
	while (mask && num < MAX_SPRITES) {
		if (mask & (1 << num)) {
			struct denise_spr *sp = &dspr[num];
			spr_arms(sp, 0);
		}
		num++;
	}
}

static void denise_shift_sprites_aga(int shift)
{
	int sidx = 0;
	while (dprspts[sidx]) {
		struct denise_spr *sp = dprspts[sidx];
		sp->dataas64 <<= shift;
		sp->databs64 <<= shift;
		if (!denise_sprfmode64) {
			// if not 64-bit FMODE: clear any bits shifted from bits 32-63.
			uae_u64 mask = ((uae_u64)((1 << shift) - 1)) << 32;
			sp->dataas64 &= ~mask;
			sp->databs64 &= ~mask;
		}
		sidx++;
	}
}

static uae_u32 denise_render_sprites_aga(int add)
{
	uae_u32 v = 0;
	uae_u32 d = 0;
	bool asp = false;
#ifdef AMIBERRY
	bool sprite_zero_autoscale = false;
#endif
	int sidx = 0;
	while (dprspts[sidx]) {
		struct denise_spr *sp = dprspts[sidx];
		int num = sp->num;
		int pix = sp->pix;
		v |= pix << (num * 2);
		v |= pix ? (1 << (num + 16)) : 0;
		sp->shift -= add;
		if (sp->shift <= 0) {
			int shift = 1;
			if (sp->shift < 0) {
				// skip pixels if sprite res > display res
				shift = sp->shift < -denise_spr_shiftsize ? 4 : 2;
			}
			sp->shift = denise_spr_shiftsize;
			if (!sp->dataas64 && !sp->databs64) {
				d |= 1 << num;
			} else if (num > 0) {
				asp = true;
#ifdef AMIBERRY
			} else {
				sprite_zero_autoscale = sprite_zero_has_crop_data(sp->dataas64, sp->databs64);
#endif
			}
			sp->pix = ((sp->dataas64 >> 63) & 1) << 0;
			sp->pix |= ((sp->databs64 >> 63) & 1) << 1;
			sp->dataas64 <<= shift;
			sp->databs64 <<= shift;
			if (!denise_sprfmode64) {
				// if not 64-bit FMODE: clear any bits shifted from bits 32-63.
				uae_u64 mask = ((uae_u64)((1 << shift) - 1)) << 32;
				sp->dataas64 &= ~mask;
				sp->databs64 &= ~mask;
			}
		}
		sidx++;
	}
	// The scalar pass has reloaded any zero phase inherited from ECS.
	denise_spr_may_have_zero_phase = false;
	if (d) {
		spr_disarms(d);
	}
	if (asp && !denise_blank_active && !sprites_hidden) {
		// only sprites 1-7
		autoscale_sprites(internal_pixel_cnt);
	}
#ifdef AMIBERRY
	if (sprite_zero_autoscale && !denise_blank_active && !sprites_hidden) {
		track_autoscale_sprite_zero(internal_pixel_cnt);
	}
#endif
	return v;
}

static uae_u32 denise_render_sprites(void)
{
	uae_u32 v = 0;
	uae_u32 d = 0;
	int sidx = 0;
	while (dprspts[sidx]) {
		struct denise_spr *sp = dprspts[sidx];
		int num = sp->num;
		int pix = sp->pix;
		v |= pix << (num * 2);
		v |= pix ? (1 << (num + 16)) : 0;
		sp->shift--;
		if (sp->shift <= 0) {
			sp->shift = denise_spr_shiftsize;
			if (!sp->dataas && !sp->databs) {
				d |= 1 << num;
			}
			sp->pix = ((sp->dataas >> 15) & 1) << 0;
			sp->pix |= ((sp->databs >> 15) & 1) << 1;
			sp->dataas <<= 1;
			sp->databs <<= 1;
		}
		sidx++;
	}
	if (d) {
		spr_disarms(d);
	}
	return v;
}
static uae_u32 denise_render_sprites_lores(void)
{
	uae_u32 v = 0;
	uae_u32 d = 0;
	int sidx = 0;
	while (dprspts[sidx]) {
		struct denise_spr *sp = dprspts[sidx];
		int num = sp->num;
		int pix = sp->pix;
		v |= pix << (num * 2);
		v |= pix ? (1 << (num + 16)) : 0;
		if (!sp->dataas && !sp->databs) {
			d |= 1 << num;
		}
		sp->pix = ((sp->dataas >> 15) & 1) << 0;
		sp->pix |= ((sp->databs >> 15) & 1) << 1;
		sp->dataas <<= 1;
		sp->databs <<= 1;
		sidx++;
	}
	if (d) {
		spr_disarms(d);
	}
	return v;
}

static uae_u32 denise_render_sprites_ecs_shres(void)
{
	uae_u32 v = 0;
	uae_u32 d = 0;
	int sidx = 0;
	while (dprspts[sidx]) {
		struct denise_spr *sp = dprspts[sidx];
		int num = sp->num;
		int pix = sp->pix;
		v |= pix << (num * 2);
		v |= pix ? (1 << (num + 16)) : 0;
		// ECS Denise + superhires:
		// Only sprites 0 to 3 support hires in shres mode.
		// Sprites 4 to 7 are always in lores and invisible but affects collisions.
		sp->shift -= sp->num >= 4 ? 1 : 2;
		if (sp->shift <= 0) {
			sp->shift = denise_spr_shiftsize;
			if (!sp->dataas && !sp->databs) {
				d |= 1 << num;
			}
			sp->pix = ((sp->dataas >> 15) & 1) << 0;
			sp->pix |= ((sp->databs >> 15) & 1) << 1;
			sp->dataas <<= 1;
			sp->databs <<= 1;
		}
		sidx++;
	}
	if (d) {
		spr_disarms(d);
	}
	return v;
}

static void do_hb(void)
{
	denise_hblank_active = denise_hblank;
	denise_vblank_active = denise_vblank;
	denise_blank_active2 = denise_hblank_active || denise_vblank_active;
	denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
	denise_sprite_blank_active = denise_blank_active;
}

static void do_hbstrt(int cnt)
{
	// move denise hcounter used to match BPLCON1 reset in HB start to hide the glitch in right edge
	if (!denise_accurate_mode) {
		denise_hcounter_cmp = denise_hcounter;
	}
	denise_hblank = true;
	if (!exthblankon_ecs) {
		hbstrt_offset = internal_pixel_cnt;
		if (delayed_vblank_ecs > 0) {
#ifdef DEBUGGER
			if (debug_dma && !denise_vblank) {
				record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_VB, true);
			}
#endif
			denise_vblank = true;
			delayed_vblank_ecs = 0;
		}
		do_hb();
		hstart_new();
		// hstop was not matched?
		if (!diwlastword_total && bpl1dat_trigger_offset >= 0) {
			diwlastword_total = internal_pixel_cnt;
		}
	}
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_HB, true);
	}
#endif
}
static void do_hbstop(int cnt)
{
	denise_hblank = false;
	if (!exthblankon_ecs) {
		hbstop_offset = internal_pixel_cnt;
		if (delayed_vblank_ecs < 0) {
#ifdef DEBUGGER
			if (debug_dma && denise_vblank) {
				record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_VB, false);
			}
#endif
			denise_vblank = false;
			delayed_vblank_ecs = 0;
		}
		do_hb();
	}
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_HB, false);
	}
#endif
}

static void do_phbstrt_aga(int cnt)
{
	denise_phblank = true;
	if (exthblankon_aga) {
		hbstrt_offset = internal_pixel_cnt;
		if (delayed_pvblank_aga > 0) {
			denise_pvblank = true;
			delayed_pvblank_aga = 0;
			denise_vblank_active = denise_pvblank;
			denise_blank_active2 = denise_hblank_active || denise_vblank_active;
			denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
		}
		hstart_new();
		do_exthblankon_aga();
		copy_strlong();
		denise_sprite_blank_active = denise_blank_active;
	}
}
static void do_phbstop_aga(int cnt)
{
	denise_phblank = false;
	if (exthblankon_aga) {
		hbstop_offset = internal_pixel_cnt;
		if (delayed_pvblank_aga < 0) {
			denise_pvblank = false;
			delayed_pvblank_aga = 0;
			denise_vblank_active = denise_pvblank;
			denise_blank_active2 = denise_hblank_active || denise_vblank_active;
			denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
		}
		do_exthblankon_aga();
		denise_sprite_blank_active = denise_blank_active;
	}
}

static void do_phbstrt_ecs(int cnt)
{
	denise_phblank = true;
	if (exthblankon_ecs) {
		hbstrt_offset = internal_pixel_cnt;
		if (delayed_vblank_ecs > 0) {
			denise_pvblank = true;
			delayed_vblank_ecs = 0;
			denise_vblank_active = denise_pvblank;
			denise_blank_active2 = denise_hblank_active || denise_vblank_active;
			denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
			denise_sprite_blank_active = denise_blank_active;
		}
		hstart_new();
		do_exthblankon_ecs();
	}
}
static void do_phbstop_ecs(int cnt)
{
	denise_phblank = false;
	if (exthblankon_ecs) {
		hbstop_offset = internal_pixel_cnt;
		if (delayed_vblank_ecs < 0) {
			denise_vblank = false;
			delayed_vblank_ecs = 0;
			denise_vblank_active = denise_pvblank;
			denise_blank_active2 = denise_hblank_active || denise_vblank_active;
			denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
			denise_sprite_blank_active = denise_blank_active;
		}
		do_exthblankon_ecs();
	}
}

static void do_hstrt_aga(int cnt)
{
	if (!denise_hdiw) {
		sprites_hidden2 &= ~1;
		sprites_hidden = sprites_hidden2;
		last_bpl_pix = 0;
		setlasthamcolor();
	}
	denise_hdiw = true;
	hstrt_offset = internal_pixel_cnt;
	if (internal_pixel_cnt < diwfirstword_total && bpl1dat_trigger_offset >= 0) {
		diwfirstword_total = internal_pixel_cnt;
	}
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_HDIW, true);
	}
#endif
}
static void do_hstop_aga(int cnt)
{
	hstop_offset = internal_pixel_cnt;
	sprites_hidden2 |= sprite_hidden_mask;
	sprites_hidden = sprites_hidden2;
	denise_hdiw = false;
	if (internal_pixel_cnt > diwlastword_total && bpl1dat_trigger_offset >= 0) {
		diwlastword_total = internal_pixel_cnt;
	}
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_HDIW, false);
	}
#endif
}
static void do_hstrt_ecs(int cnt)
{
	if (!denise_hdiw) {
		sprites_hidden2 &= ~1;
		sprites_hidden = sprites_hidden2;
		last_bpl_pix = 0;
		setlasthamcolor();
		if (sprite_pixdata) {
			// sprite can collide with zero bitplane under the border. OCS/ECS only.
			denise_collide_sprites(0, sprite_pixdata);
		}
	}
	hstrt_offset = internal_pixel_cnt;
	denise_hdiw = true;
	if (internal_pixel_cnt < diwfirstword_total && bpl1dat_trigger_offset >= 0) {
		diwfirstword_total = internal_pixel_cnt;
	}
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_HDIW, true);
	}
#endif
}
static void do_hstop_ecs(int cnt)
{
	hstop_offset = internal_pixel_cnt;
	denise_hdiw = false;
	if (denisea1000) {
		// A1000 sprite ends 1 lores pixel later
		sprites_hidden2 |= sprite_hidden_mask;
	} else {
		sprites_hidden2 |= sprite_hidden_mask;
		sprites_hidden = sprites_hidden2;
	}
	if (internal_pixel_cnt > diwlastword_total && bpl1dat_trigger_offset >= 0) {
		diwlastword_total = internal_pixel_cnt;
	}
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_HDIW, false);
	}
#endif
}

// fast mode hblank handling
static void check_fast_hb(void)
{
	if (!exthblankon_aga && !exthblankon_ecs) {
		if (delayed_vblank_ecs > 0) {
			denise_vblank = true;
			delayed_vblank_ecs = 0;
		} else if (delayed_vblank_ecs < 0) {
			denise_vblank = false;
			delayed_vblank_ecs = 0;
		}
		denise_hblank = true;
		do_hb();
	} else {
		if (delayed_pvblank_aga > 0) {
			denise_pvblank = true;
			delayed_pvblank_aga = 0;
			denise_vblank_active = denise_pvblank;
			denise_blank_active2 = denise_hblank_active || denise_vblank_active;
			denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
		}
		if (delayed_pvblank_aga < 0) {
			denise_pvblank = false;
			delayed_pvblank_aga = 0;
			denise_vblank_active = denise_pvblank;
			denise_blank_active2 = denise_hblank_active || denise_vblank_active;
			denise_blank_active = denise_blank_enabled ? denise_blank_active2 : false;
		}
		if (exthblankon_aga) {
			do_exthblankon_aga();
		}
		denise_phblank = true;
	}
	hstart_new();
}

// fix strobe position after fast mode
static void denise_handle_quick_strobe(uae_u16 strobe, int offset, int vpos)
{
	struct denise_rga rd = { 0 };
	rd.rga = strobe;
	rd.v = 2;
	denise_hcounter_new += maxhpos * 2;
	denise_hcounter_new &= 511;
	denise_hcounter = denise_hcounter_new;
	denise_hcounter_cmp = denise_hcounter;
	denise_vblank_ocs_prev = false;

	//write_log("%d %04x %d %d\n", vpos, strobe, offset, denise_hcounter_new);

	handle_strobes(&rd);
	if (denise_hcounter_new == 1 * 2) {
		// 3 = refresh offset, 2 = pipeline delay
		denise_hcounter_new = (offset - 3 - 2) * 2 + 2;
		denise_hcounter = denise_hcounter_new;
		denise_hcounter_cmp = denise_hcounter;
		check_fast_hb();
	}
}

bool denise_update_reg_queued(uae_u16 reg, uae_u64 v, uae_u32 linecnt)
{
	int wp = rga_denise_fast_write.load(std::memory_order_relaxed);
	if (((wp + 1) & (DENISE_RGA_SLOT_FAST_TOTAL - 1)) == rga_denise_fast_read.load(std::memory_order_acquire)) {
		return false;
	}
	struct denise_rga *r = &rga_denise_fast[wp];
	r->rga = reg;
	r->v64 = v;
	r->line = linecnt;
	wp++;
	wp &= DENISE_RGA_SLOT_FAST_TOTAL - 1;
	rga_denise_fast_write.store(wp, std::memory_order_release);
	return true;
}

static inline bool denise_nontrigger_bpldat(uae_u16 rga)
{
	return static_cast<unsigned int>(rga - 0x112) <= 0x0c && !(rga & 1);
}

static inline bool try_aga_bpldat_write(const struct denise_rga *rd)
{
	if (!aga_mode || rd->flags || !denise_nontrigger_bpldat(rd->rga)) {
		return false;
	}
	bplxdat_64[(rd->rga - 0x110) / 2] = rd->v64;
	return true;
}

// Keep the generated renderers' many inlined CCK copies unchanged.
template<bool fast_bpldata = false>
#if defined(__GNUC__)
static inline __attribute__((always_inline)) void do_denise_cck(int linecnt, int startpos, int i)
#else
STATIC_INLINE void do_denise_cck(int linecnt, int startpos, int i)
#endif
{
	int idxp = (i + startpos + 1) & DENISE_RGA_SLOT_MASK;
	int idx0 = (i + startpos - 0) & DENISE_RGA_SLOT_MASK;
	int idx1 = (i + startpos - 1) & DENISE_RGA_SLOT_MASK;
	int idx2 = (i + startpos - 1) & DENISE_RGA_SLOT_MASK;
	int idx3 = (i + startpos - 2) & DENISE_RGA_SLOT_MASK;

	denise_hcounter_new = denise_hcounter + 2;
	denise_hcounter_new &= 511;

	flush_fast_rga(linecnt);

	struct denise_rga *rd;

	rd = &rga_denise[idx1];
	if (rd->line == linecnt) {
		if (!fast_bpldata || !try_aga_bpldat_write(rd)) {
			expand_drga(rd);
		}
	}

	rd = &rga_denise[idx0];
	if (rd->line == linecnt) {
		if (!fast_bpldata || !denise_nontrigger_bpldat(rd->rga)) {
			expand_drga_early(rd);
		}
	}

#ifdef DEBUGGER
	if (rd->dr) {
		uae_u32 f0;
		if (debug_dma_ptr->denise_evt[1] & DENISE_EVENT_COPIED)  {
			f0 = debug_dma_ptr->denise_evt[1];
		} else {
			f0 = debug_dma_ptr->denise_evt[0];
			debug_dma_ptr->denise_evt[1] = f0;
			debug_dma_ptr->denise_evt_changed[1] = 0;
		}
		f0 &= ~(DENISE_EVENT_COPIED | DENISE_EVENT_UNKNOWN);
		debug_dma_ptr = rd->dr;
		debug_dma_ptr->dhpos[0] = denise_hcounter;
		debug_dma_ptr->denise_evt[0] = f0;
		debug_dma_ptr->denise_evt_changed[0] = 0;
		debug_dma_ptr->denise_evt[1] = 0;
		debug_dma_ptr->denise_evt_changed[1] = 0;
		debug_dma_dhpos_odd = &debug_dma_ptr->dhpos[1];
	}
#endif

	rd = &rga_denise[idxp];
	if (rd->line == linecnt && (!fast_bpldata || !denise_nontrigger_bpldat(rd->rga))) {
		expand_drga_early2x(rd);
	}

	if (!aga_mode && ecs_denise) {
		int idbe = (i + startpos - 3) & DENISE_RGA_SLOT_MASK;
		rd = &rga_denise[idbe];
		if (rd->line == linecnt) {
			expand_drga_blanken(rd);
		}
	}

}

static void burst_enable(void)
{
	denise_burst = true;
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_BURST, true);
	}
#endif
}
static void burst_disable(void)
{
	denise_burst = false;
#ifdef DEBUGGER
	if (debug_dma) {
		record_dma_event_denise(debug_dma_ptr, denise_cycle_half, DENISE_EVENT_BURST, false);
	}
#endif
}

static void lts_unaligned_ecs(int, int, int);
static void lts_unaligned_aga(int, int, int);
#ifdef AMIBERRY
static void lts_aga_collision_hires(int, int, int);
enum AgaCollisionSpanResult {
	AGA_COLLISION_SPAN_STOP = -1,
	AGA_COLLISION_SPAN_HALF0 = 0,
	AGA_COLLISION_SPAN_HALF1 = 1,
};
static NOINLINE int lts_aga_collision_hires_span(void);
#endif

#ifdef AMIBERRY
static bool checkhorizontal1_ecs_events(int cnt, int cnt_next, int h);

// OCS/ECS counterpart of the checkhorizontal1_aga() fast reject: positions
// with no horizontal event, burst edge or pending unaligned work skip the
// full chain. Only the per-call csync delay remains. Counters outside the
// table take the full chain, so the reject is exact.
#if defined(__GNUC__)
static inline __attribute__((always_inline)) bool checkhorizontal1_ecs(int cnt, int cnt_next, int h)
#else
STATIC_INLINE bool checkhorizontal1_ecs(int cnt, int cnt_next, int h)
#endif
{
#if !DEBUG_ALWAYS_UNALIGNED_DRAWING
	if (denise_hevent_valid && !reswitch_unalign && !exthblankon_ecsonly && !bpl1dat_unalign
		&& static_cast<unsigned int>(cnt) < DENISE_HEVENT_POSITIONS
		&& static_cast<unsigned int>(cnt_next) < DENISE_HEVENT_POSITIONS
		&& !denise_hevent_cnt[cnt] && !denise_hevent_next[cnt_next]
		&& cnt != 0x40 && cnt != 0x52
		&& !(h && spr_unalign_reg[0])) {
		denise_cycle_half = h;
		// Delay by 1 lores pixel
		denise_csync_blanken2 = denise_csync_blanken;
		return false;
	}
#endif
	return checkhorizontal1_ecs_events(cnt, cnt_next, h);
}

static bool checkhorizontal1_ecs_events(int cnt, int cnt_next, int h)
#else
static bool checkhorizontal1_ecs(int cnt, int cnt_next, int h)
#endif
{
	denise_cycle_half = h;
	if (reswitch_unalign) {
		lts_unaligned_ecs(cnt, cnt_next, h);
#if 0
		if (reswitch_unalign == 1) {
			bplcon1_shift_mask &= 7;
			bplcon1_shift[0] &= 7;
			bplcon1_shift[1] &= 7;
		}
#endif
		if (reswitch_unalign > 0) {
			reswitch_unalign--;
		} else {
			reswitch_unalign++;
		}
		if (reswitch_unalign == 0) {
			update_bplcon1();
		}
		return true;
	}
#if DEBUG_ALWAYS_UNALIGNED_DRAWING
	lts_unaligned_ecs(cnt, cnt_next, h);
#endif
	if (h && spr_unalign_reg[0]) {
		matchsprites2(cnt << 2);
		sprwrite(spr_unalign_reg[0] - 0x140, spr_unalign_val[0]);
		spr_unalign_reg[0] = 0;
	}
#if DEBUG_ALWAYS_UNALIGNED_DRAWING
	return true;
#endif
	if (cnt == denise_hstrt_lores) {
		do_hstrt_ecs(cnt);
	}
	if (cnt == denise_hstop_lores) {
		do_hstop_ecs(cnt);
	}
	if (cnt_next == denise_hbstrt_lores) {
		do_hbstrt(cnt);
	}
	if (cnt_next == denise_hbstop_lores) {
		do_hbstop(cnt);
	}
	if (!exthblankon_ecs && cnt_next == denise_strlong_lores) {
		copy_strlong();
	}
	if (cnt == 0x40) { // BURST signal activation
		burst_enable();
	}
	if (cnt == 0x52) { // BURST signal deactivation
		burst_disable();
	}
	if (exthblankon_ecsonly) {
		do_exthblankon_ecs();
	}
	if (bpl1dat_unalign) {
		if (h && bpl1dat_unalign > 0) {
			bpl1dat_unalign = 0;
			bpl1dat_enable_bpls();
		} else if (!h && bpl1dat_unalign < 0) {
			bpl1dat_trigger = false;
			bpl1dat_unalign = 0;
		}
	}
	// Delay by 1 lores pixel
	denise_csync_blanken2 = denise_csync_blanken;
	return false;
}

#ifdef AMIBERRY
static bool checkhorizontal1_aga_events(int cnt, int cnt_next, int h);

// The caller has established HIRES subpixel collisions for this half.
// Both paths consume the half, including its counter and latch updates.
static inline void render_aga_collision_hires_half(int cnt, int cnt_next, int h)
{
	denise_cycle_half = h;
#if !DEBUG_ALWAYS_UNALIGNED_DRAWING
	if (denise_hevent_valid
		&& static_cast<unsigned int>(cnt) < DENISE_HEVENT_POSITIONS
		&& static_cast<unsigned int>(cnt_next) < DENISE_HEVENT_POSITIONS
		&& !denise_hevent_cnt[cnt] && !denise_hevent_next[cnt_next]) {
		lts_aga_collision_hires(cnt, cnt_next, h);
		return;
	}
#endif
	lts_unaligned_aga(cnt, cnt_next, h);
}

// Called twice per CCK by every AGA line renderer. Almost every position
// matches no horizontal event; reject those without the full compare chain.
// Counters outside the table (such as the -1 line-start sentinel, which can
// equal a disabled -1 position) always take the full chain, so the reject is
// exact. Forced inline: GCC otherwise keeps it out of line across ~200 callers.
#if defined(__GNUC__)
static inline __attribute__((always_inline)) bool checkhorizontal1_aga(int cnt, int cnt_next, int h)
#else
STATIC_INLINE bool checkhorizontal1_aga(int cnt, int cnt_next, int h)
#endif
{
	const bool collision_samples = aga_subpixel_collisions();
#ifdef AMIBERRY
	if (collision_samples && hresolution == RES_HIRES) {
		render_aga_collision_hires_half(cnt, cnt_next, h);
		return true;
	}
#endif
#if !DEBUG_ALWAYS_UNALIGNED_DRAWING
	if (denise_hevent_valid
		&& static_cast<unsigned int>(cnt) < DENISE_HEVENT_POSITIONS
		&& static_cast<unsigned int>(cnt_next) < DENISE_HEVENT_POSITIONS
		&& !denise_hevent_cnt[cnt] && !denise_hevent_next[cnt_next]) {
		if (!collision_samples && aga_unalign0 <= 0 && aga_unalign1 <= 0
			&& !(h && (spr_unalign_reg[0] || spr_unalign_reg[1]))) {
			denise_cycle_half = h;
			return false;
		}
	}
#endif
	return checkhorizontal1_aga_events(cnt, cnt_next, h);
}

static bool checkhorizontal1_aga_events(int cnt, int cnt_next, int h)
#else
static bool checkhorizontal1_aga(int cnt, int cnt_next, int h)
#endif
{
	denise_cycle_half = h;
	if (aga_subpixel_collisions()) {
		lts_unaligned_aga(cnt, cnt_next, h);
		return true;
	}
#if DEBUG_ALWAYS_UNALIGNED_DRAWING
	lts_unaligned_aga(cnt, cnt_next, h);
	return true;
#endif
	if (aga_unalign0 > 0 && !h) {
		aga_unalign0--;
		lts_unaligned_aga(cnt, cnt_next, h);
		return true;
	}
	if (aga_unalign1 > 0 && h) {
		aga_unalign1--;
		lts_unaligned_aga(cnt, cnt_next, h);
		return true;
	}
	if (borderblank) {
		if (cnt == denise_brdstrt_lores) {
			lts_unaligned_aga(cnt, cnt_next, h);
			return true;
		}
		if (cnt == denise_brdstop_lores) {
			lts_unaligned_aga(cnt, cnt_next, h);
			return true;
		}
	}
	if (cnt == denise_hstrt_lores) {
		if (denise_hstrt_unalign) {
			lts_unaligned_aga(cnt, cnt_next, h);
			return true;
		}
		do_hstrt_aga(cnt);
	}
	if (cnt == denise_hstop_lores) {
		if (denise_hstop_unalign) {
			lts_unaligned_aga(cnt, cnt_next, h);
			return true;
		}
		do_hstop_aga(cnt);
	}
	if (cnt_next == denise_hbstrt_lores) {
		do_hbstrt(cnt);
	}
	if (cnt_next == denise_hbstop_lores) {
		do_hbstop(cnt);
	}
	if (cnt_next == denise_phbstrt_lores) {
		if (denise_phbstrt_unalign) {
			lts_unaligned_aga(cnt, cnt_next, h);
			return true;
		}
		do_phbstrt_aga(cnt_next);
	}
	if (cnt_next == denise_phbstop_lores) {
		if (denise_phbstop_unalign) {
			lts_unaligned_aga(cnt, cnt_next, h);
			return true;
		}
		do_phbstop_aga(cnt_next);
	}
	if (!exthblankon_aga && cnt_next == denise_strlong_lores) {
		if (!denise_strlong_unalign) {
			copy_strlong();
		} else {
			lts_unaligned_aga(cnt, cnt_next, h);
			return true;
		}
	}
	if (h && (spr_unalign_reg[0] || spr_unalign_reg[1])) {
		lts_unaligned_aga(cnt, cnt_next, h);
		return true;
	}
	return false;
}

#define SPRITE_NEAREST_MIN -3

static void matchsprites2(int cnt)
{
	int sidx = 0;
	while (dprspt[sidx]) {
		struct denise_spr *sp = dprspt[sidx];
		if (sp->armed) {
			if  (cnt == (sp->xpos & ~3)) {
				if (sp->shiftercopydone) {
					sp->shiftercopydone = false;
				} else {
					sp->dataas = sp->dataa;
					sp->databs = sp->datab;

					// ECS Denise + hires sprite bit and not superhires: leftmost pixel is not drawn and ignores collisions.
					if (ecs_denise_only && denise_res < RES_SUPERHIRES && (sp->xpos & 3)) {
						sp->dataas &= 0x7fff;
						sp->databs &= 0x7fff;
					}

					if (sp->dataas || sp->databs) {
						spr_arms(sp, 1);
					}
				}
			}
		}
		sidx++;
	}
}

static void matchsprites2_ecs_shres(int cnt)
{
	int sidx = 0;
	while (dprspt[sidx]) {
		struct denise_spr *sp = dprspt[sidx];
		if (sp->armed) {
			if  (cnt == sp->xpos) {
				if (sp->shiftercopydone) {
					sp->shiftercopydone = false;
				} else {
					sp->dataas = sp->dataa;
					sp->databs = sp->datab;
					if (sp->dataas || sp->databs) {
						spr_arms(sp, 1);
					}
				}
			}
		}
		sidx++;
	}
}
static void matchsprites_ecs_shres(int cnt)
{
	denise_spr_nearestcnt--;
	if (denise_spr_nearestcnt < 0 && denise_spr_nearestcnt >= SPRITE_NEAREST_MIN) {
		matchsprites2_ecs_shres(cnt);
		spr_nearest();
	}
}

static void matchsprites(int cnt)
{
	denise_spr_nearestcnt--;
	if (denise_spr_nearestcnt < 0 && denise_spr_nearestcnt >= SPRITE_NEAREST_MIN) {
		matchsprites2(cnt);
		spr_nearest();
	}
}

static void matchsprites2_aga(int cnt)
{
	const int xposmask = denise_xposmask | (aga_subpixel_collisions() ? 3 : 0);
	const int target = cnt & xposmask;
	const int position_mask = xposmask & (SPRITE_XPOS_ARMED - 1);
#ifdef HAVE_NEON
	const uint16x8_t positions = vld1q_u16(dprspt_xpos);
	const uint16x8_t equal = vceqq_u16(vandq_u16(positions, vdupq_n_u16(position_mask)),
		vdupq_n_u16(target));
	// Keep the armed bit from each equal lane, then visit in dprspt order.
	const uint8x8_t armed_equal = vshrn_n_u16(vandq_u16(equal, positions), 8);
	uae_u64 matches = vget_lane_u64(vreinterpret_u64_u8(armed_equal), 0) & 0x8080808080808080ULL;
	for (; matches; matches &= matches - 1) {
#ifdef _MSC_VER
		unsigned long bit;
		_BitScanForward64(&bit, matches);
#else
		const int bit = __builtin_ctzll(matches);
#endif
		const int i = bit >> 3;
#else
	for (int i = 0; i < denise_spr_nr_armed; i++) {
		if ((dprspt_xpos[i] & position_mask) != target) {
			continue;
		}
#endif
		struct denise_spr *sp = dprspt[i];
		if (sp->shiftercopydone) {
			sp->shiftercopydone = false;
		} else {
			sp->dataas64 = sp->dataa64;
			sp->databs64 = sp->datab64;
			if (sp->dataas64 || sp->databs64) {
				spr_arms(sp, 1);
			}
		}
	}
}

static void matchsprites_aga(int cnt)
{
	denise_spr_nearestcnt--;
	if (denise_spr_nearestcnt < 0 && denise_spr_nearestcnt >= SPRITE_NEAREST_MIN) {
		matchsprites2_aga(cnt);
		spr_nearest();
	}
}

// Each 16-bit slot holds the sprite disarm mask and two crop flags.
enum AgaSpriteBurstEvent {
	AGA_SPRITE_BURST_DISARM = 0xff,
	AGA_SPRITE_BURST_CROP = 0x100,
	AGA_SPRITE_BURST_CROP_ZERO = 0x200,
};

static inline bool aga_sprite_half_without_match()
{
	// matchsprites_aga() tests the countdown after decrementing it.
	return denise_spr_nearestcnt >= 4 || denise_spr_nearestcnt < SPRITE_NEAREST_MIN + 1;
}

static inline bool aga_sprite_half_lores_clock()
{
	return denise_spr_shiftsize == 4 && !denise_spr_may_have_zero_phase;
}

static inline uae_u32 aga_sprite_burst_sample(int num, int pix)
{
	return (pix << (num * 2)) | (pix ? 1u << (num + 16) : 0);
}

static inline int aga_sprite_burst_next_pixel(uae_u64 a, uae_u64 b)
{
	return (a >> 63) | ((b >> 62) & 2);
}

static inline unsigned aga_sprite_burst_shift(denise_spr& sp, int phase, int pix,
	uae_u64 a, uae_u64 b, uae_u64 shift_mask, bool visible)
{
	const bool expired = !(a | b);
	sp.pix = pix;
	sp.dataas64 = (a << 1) & shift_mask;
	sp.databs64 = (b << 1) & shift_mask;
	// A survivor counts down for the remaining 4 - phase slots.
	sp.shift = expired ? 4 : phase;

	if (expired) {
		return 1u << sp.num;
	}
	if (visible) {
		if (sp.num) {
			return AGA_SPRITE_BURST_CROP;
		}
#ifdef AMIBERRY
		if (sprite_zero_has_crop_data(a, b)) {
			return AGA_SPRITE_BURST_CROP_ZERO;
		}
#endif
	}
	return 0;
}

static inline uae_u64 aga_sprite_burst_shift_mask()
{
	return denise_sprfmode64 ? ~uae_u64{0} : ~(uae_u64{1} << 32);
}

// Only used in a half-cycle with no beam or delayed register events.
static inline bool denise_sprite_burst_aga(uae_u32 (&vs)[4], uae_u64& events)
{
	if (!denise_spr_nr_armeds || !aga_sprite_half_lores_clock() || !aga_sprite_half_without_match()) {
		return false;
	}
	denise_spr_nearestcnt -= 4;

	vs[0] = vs[1] = vs[2] = vs[3] = 0;
	events = 0;
	const bool visible = !denise_blank_active && !sprites_hidden;
	const auto shift_mask = aga_sprite_burst_shift_mask();
	for (int i = 0; dprspts[i]; ++i) {
		auto& sp = *dprspts[i];
		// Arms start at 4 (ECS may use 2 or the guarded 0); all serializers
		// reload to 1, 2 or 4 on expiry. Thus a live phase is in [1, 4].
		const int phase = sp.shift;
		assert(phase >= 1 && phase <= 4);
		const auto old = aga_sprite_burst_sample(sp.num, sp.pix);
		const auto a = sp.dataas64;
		const auto b = sp.databs64;
		const int pix = aga_sprite_burst_next_pixel(a, b);
		vs[0] |= old;
		if (phase < 4) {
			const auto next = aga_sprite_burst_sample(sp.num, pix);
			// A sprite owns disjoint bits, so its XOR change can be applied
			// to all samples starting with the slot after its shift.
			vs[phase] |= old ^ next;
		}

		const auto event = aga_sprite_burst_shift(sp, phase, pix, a, b, shift_mask, visible);
		events |= uae_u64{event} << (16 * (phase - 1));
	}
	vs[1] ^= vs[0];
	vs[2] ^= vs[1];
	vs[3] ^= vs[2];
	return true;
}

static inline void denise_sprite_burst_event_aga(unsigned event, int position)
{
	// Reselecting the renderer when the last sprite expires can change
	// bitplane and output state. Keep that call in the original slot.
	if (event & AGA_SPRITE_BURST_DISARM) {
		spr_disarms(event & AGA_SPRITE_BURST_DISARM);
	}
	if (event & AGA_SPRITE_BURST_CROP) {
		autoscale_sprites(position);
	}
#ifdef AMIBERRY
	if (event & AGA_SPRITE_BURST_CROP_ZERO) {
		track_autoscale_sprite_zero(position);
	}
#endif
}

static inline void denise_sprite_burst_events_aga(uae_u64& events, int position)
{
	const uae_u16 event = static_cast<uae_u16>(events);
	events >>= 16;
	if (event) {
		denise_sprite_burst_event_aga(event, position);
	}
}

#ifdef AMIBERRY
static NOINLINE bool aga_sprite_half_replay_no_match(int cnt, bool expires)
{
	const int count = denise_spr_nr_armed;
	if (!count && expires) {
		// Expiring the last shifter can reselect the renderer or change
		// subpixel collision mode before a later slot resets the countdown.
		return false;
	}
	if (count) {
		// All four slots share the high bits. Use the actual comparator mask
		// (including FMODE aliasing) and ignore the subpixel bits.
		const uae_u16 mask = (denise_xposmask & (SPRITE_XPOS_ARMED - 1) & ~3) | SPRITE_XPOS_ARMED;
		const uae_u16 target = (cnt & mask) | SPRITE_XPOS_ARMED;
#ifdef HAVE_NEON
		if (count > 1) {
			const auto positions = vld1q_u16(dprspt_xpos);
			const auto equal = vceqq_u16(vandq_u16(positions, vdupq_n_u16(mask)), vdupq_n_u16(target));
			if (vmaxvq_u16(equal)) {
				return false;
			}
		} else
#endif
		{
			for (int i = 0; i < count; ++i) {
				if ((dprspt_xpos[i] & mask) == target) {
					return false;
				}
			}
		}
	}

	// The first test is at max(0, countdown). No comparator can start a
	// shifter, and neither the beam counters nor the reset inputs can change.
	int slots_left = 3 - std::max(0, denise_spr_nearestcnt);
	spr_nearest();
	const int reset = denise_spr_nearestcnt;
	int nearest = reset;
	while (slots_left-- > 0) {
		if (--nearest < 0 && nearest >= SPRITE_NEAREST_MIN) {
			nearest = reset;
		}
	}
	denise_spr_nearestcnt = nearest;
	return true;
}

static inline bool denise_sprite_uniform_half_aga(int& num, int& raw, int cnt, int start, bool visible)
{
	auto* sp = dprspts[0];
	int phase = 4;
	uae_u64 a = 0, b = 0;
	int pix = 0;
	if (sp) {
		if (dprspts[1] || !aga_sprite_half_lores_clock()) {
			return false;
		}
		phase = sp->shift;
		assert(phase >= 1 && phase <= 4);
		a = sp->dataas64;
		b = sp->databs64;
		pix = aga_sprite_burst_next_pixel(a, b);
		// The old pixel is sampled before the shift. Expiry has next pixel zero,
		// so an early expiry is uniform only when the old pixel was already zero.
		if (phase != 4 && pix != sp->pix) {
			return false;
		}
	}
	if (aga_sprite_half_without_match()) {
		denise_spr_nearestcnt -= 4;
	} else if (!aga_sprite_half_replay_no_match(cnt, sp && !(a | b))) {
		return false;
	}
	if (!sp) {
		num = raw = 0;
		return true;
	}
	num = sp->num;
	raw = sp->pix;
	const auto event = aga_sprite_burst_shift(*sp, phase, pix, a, b, aga_sprite_burst_shift_mask(), visible);
	if (event) {
		internal_pixel_cnt = start + phase - 1;
		denise_sprite_burst_event_aga(event, internal_pixel_cnt);
	}
	return true;
}
#endif

static uae_u16 s_bplcon0, s_bplcon1, s_bplcon2, s_bplcon3, s_bplcon4, s_fmode;
static int denise_hcounter_s, denise_hcounter_cmp_s, denise_hcounter_next_s;
void denise_store_registers(void)
{
	denise_hcounter_s = denise_hcounter; 
	denise_hcounter_cmp_s = denise_hcounter_cmp;
	denise_hcounter_next_s = denise_hcounter_next;
	s_bplcon0 = bplcon0_denise;
	s_bplcon1 = bplcon1_denise;
	s_bplcon2 = bplcon2_denise;
	s_bplcon3 = bplcon3_denise;
	s_bplcon4 = bplcon4_denise;
	s_fmode = fmode_denise;
}
void denise_restore_registers(void)
{
	denise_hcounter = denise_hcounter_s;
	denise_hcounter_cmp = denise_hcounter_cmp_s;
	denise_hcounter_next = denise_hcounter_next_s;
	expand_bplcon0(s_bplcon0);
	expand_bplcon1(s_bplcon1);
	expand_bplcon2(s_bplcon2);
	expand_bplcon3(s_bplcon3);
	expand_bplcon4_spr(s_bplcon4);
	expand_bplcon4_bm(s_bplcon4);
	delayed_fmode = s_fmode;
	expand_fmode(s_fmode);
}

void set_drawbuffer(void)
{
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;

	if (!drawing_can_lineoptimizations()) {
		// full line is drawn because overlay graphics can be drawn on top of border and blanking
		full_line_draw = true;
		vidinfo->inbuffer = &vidinfo->tempbuffer;
		struct vidbuffer *vb = &vidinfo->tempbuffer;
		if (!vb->outwidth || !vb->outheight) {
			struct vidbuffer *vb2 = &vidinfo->drawbuffer;
			vb->outwidth = vb2->outwidth;
			vb->outheight = vb2->outheight;
			vb->inwidth = vb2->inwidth;
			vb->inheight = vb2->inheight;
			vb->extrawidth = vb2->extrawidth;
			vb->extraheight = vb2->extraheight;
			vb->xoffset = vb2->xoffset;
			vb->yoffset = vb2->yoffset;
			vb->inxoffset = vb2->inxoffset;
			vb->inyoffset = vb2->inyoffset;
			vb->monitor_id = vb2->monitor_id;
		}
	} else {
		full_line_draw = false;
		vidinfo->inbuffer = &vidinfo->drawbuffer;
	}
}

bool start_draw_denise(void)
{
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;
	struct vidbuffer *vb = &vidinfo->drawbuffer;

	if (thread_debug_lock) {
		return true;
	}

	vidinfo->outbuffer = vb;

	if (!lockscr(vb, false, display_reset > 0)) {
		return false;
	}

	thread_debug_lock = true;

	set_drawbuffer();
	if (vidinfo->outbuffer != vidinfo->inbuffer) {
		vidinfo->inbuffer->locked = vidinfo->outbuffer->locked;
	}
	init_row_map();

	denise_y_start = 0;
	denise_y_end = -1;

	return true;
}

void end_draw_denise(void)
{
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;
	struct vidbuffer *vb = &vidinfo->drawbuffer;

	if (thread_debug_lock) {
		draw_denise_line_queue_flush();

		thread_debug_lock = false;

		unlockscr(vb, denise_y_start, denise_y_end);

		if (vidinfo->outbuffer != vidinfo->inbuffer) {
			vidinfo->inbuffer->locked = vidinfo->outbuffer->locked;
		}
	}
}

static void set_pixtotal_max(void)
{
	denise_pixtotal_max = denise_pixtotal_totalmax;
	if (buf1) {
		int maxw = addrdiff((uae_u32*)xlinebuffer_end, (uae_u32*)xlinebuffer);
		maxw >>= lts_hres_shift;
		int resw = denise_pixtotal_max;
		if (resw > maxw) {
			denise_pixtotal_max = maxw;
		}
		int xshift = linetoscr_x_adjust >> lts_hres_shift;
		if (xshift > 0) {
			denise_pixtotal_max -= xshift * 2;
		}
		denise_pixtotal_max_buf_1x = ((uae_u32*)xlinebuffer) + (denise_pixtotal_max << lts_hres_shift);
		if (denise_pixtotal_max_buf_1x > (uae_u32*)xlinebuffer_end) {
			denise_pixtotal_max_buf_1x = (uae_u32*)xlinebuffer_end;
		}
		denise_pixtotal_max_buf_2x = denise_pixtotal_max_buf_1x - 1;
		denise_pixtotal_max_buf_4x = denise_pixtotal_max_buf_1x - 3;

	} else {
		denise_pixtotal_max = -0x7fffffff;
	}
}

// emulate black level calibration (vb and hb)
static uae_u8 blc_prev[3];
static void emulate_black_level_calibration(uae_u32 *b1, uae_u32 *b2, uae_u32 *db, int dtotal, int cstart, int clen)
{
	bool useb2 = b1 != b2 && b2;
	int shift = hresolution + 1;
	int off = cstart << shift;

	off -= denise_pixtotalskip_start << shift;

	uae_u32 vv[3] = { 0 };
	int cnt = 0;
	for (int i = 0; i < (clen << shift); i++) {
		int j = off + i;
		if (j >= 0) {
			uae_u32 v = db[j];
			uae_u8 vi;
			vi = (v >> 16) & 0xff;
			vv[0] += vi;
			vi = (v >> 8) & 0xff;
			vv[1] += vi;
			vi = (v >> 0) & 0xff;
			vv[2] += vi;
			cnt++;
		}
	}
	if (!cnt) {
		memcpy(b1, db, (dtotal * sizeof(uae_u32)) << shift);
		if (useb2) {
			memcpy(b2, db, (dtotal * sizeof(uae_u32)) << shift);
		}
		return;
	}

	if (currprefs.display_calibration > 1) {
		db[off] = 0xff0000;
		db[off + (clen << shift) - 1] = 0xff0000;

		b1[off] = 0xff0000;
		b1[off + (clen << shift) - 1] = 0xff0000;
	}

	int outc[3];
	for (int i = 0; i < 3; i++) {
		outc[i] = vv[i] / cnt;
	}

//	if (outc[0] > 10 || outc[1] > 10 || outc[2] > 10)
//		write_log("%02x %02x %02x\n", outc[0], outc[1], outc[2]);

	if (outc[0] <= 3 && outc[1] <= 3 && outc[2] <= 3) {
		memcpy(b1, db, (dtotal * sizeof(uae_u32)) << shift);
		if (useb2) {
			memcpy(b2, db, (dtotal * sizeof(uae_u32)) << shift);
		}
	} else {
		for (int i = 0; i < (dtotal << shift); i++) {
			uae_u32 v = *db++;
			if (i >= (clen << shift)) {
				uae_u8 c[3];
				c[0] = v >> 16;
				c[1] = v >> 8;
				c[2] = v >> 0;
				for (int j = 0; j < 3; j++) {
					if (outc[j] > 0) {
						if (c[j] <= outc[j]) {
							c[j] = 0;
						} else {
							uae_u8 cc = c[j] - outc[j];
							c[j] = cc;
						}
					}
				}
				v = (c[0] << 16) | (c[1] << 8) | (c[2] << 0);
			}
			*b1++ = v;
			if (useb2) {
				*b2++ = v;
			}
		}
	}
}

// ultra extreme debug pixel patterns
static bool dmadebugtoggle;
static uint32_t decode_denise_specials_debug(uint32_t v, int inc)
{
	uae_u32 vd = v;
	bool vdset = false;

	if ((decode_specials_debug & 15) > 1) {
		int t = ((inc >> 1) + this_line->linear_vpos + 1) & 3;
		if (denise_blank_active2) {
			if (t == 0) {
				v = 0;
			} else if (t == 2) {
				v = xcolors[0x111];
			}
			vd = 0;
			vdset = true;
		}
		if (v & 0x01000000) {
			if (t == 0) {
				v = xcolors[0x686];
			}
		}
		if (debug_special_csync) {
			if (new_beamcon0 & BEAMCON0_BLANKEN) {
				if (denise_csync_blanken) {
					v = xcolors[0x006];
				} else if (denise_csync) {
					v = xcolors[0x060];
				}
			} else if (denise_csync) {
				v = xcolors[0x060];
			}
		} else if (debug_special_hvsync) {
			uae_u16 c = 0;
			if (denise_hsync) {
				c |= 0x006;
			}
			if (denise_vsync) {
				c |= 0x060;
			}
			if (c) {
				v = xcolors[c];
			}
		}
	}
	if (debug_dma == 2 && debug_dma_ptr) {
		uae_u32 cv = 0;
		int t = 0;
		if (dmadebugtoggle) {
			t = get_dma_debug_color(debug_dma_ptr, this_line->linear_vpos, &cv);
			if ((this_line->linear_vpos & 1) && dmadebugtoggle) {
				if (t) {
					v = cv;
				}
			}
			if (t > 1) {
				v = cv;
			}
		}
		if (!(this_line->linear_vpos & 1)) {
			dmadebugtoggle = false;
		}
		dmadebugtoggle = !dmadebugtoggle;
		if (!t) {
			//v >>= 1;
			//v &= 0x7f7f7f7f;
		}
	}
	*buf_d++ = vdset ? vd : v;
	return v;
}

static void flush_null(void)
{
	if (aga_mode) {
		do_aga_unaligned0();
		do_aga_unaligned1(-1);
	} else {
		do_ecs_unaligned1();
		do_ecs_unaligned();
	}
}

static void lts_null(void)
{
	while (denise_cck < denise_endcycle) {
		do_denise_cck(denise_linecnt, denise_startpos, denise_cck);
		if (lts_changed) return;
		for (int h = 0; h < 2; h++) {
			denise_cycle_half = h;
			if (h) {
				denise_hcounter_next = denise_hcounter_new;
			}

			if (aga_mode) {
				checkhorizontal1_aga(denise_hcounter, denise_hcounter_prev, h);
			} else {
				int cnt = denise_hcounter << 2;
				checkhorizontal1_ecs(cnt, denise_hcounter_next, h);
			}
			flush_null();

#ifdef DEBUGGER
			*debug_dma_dhpos_odd = denise_hcounter;
#endif
			denise_hcounter_cmp++;
			denise_hcounter_cmp &= 511;
			denise_hcounter++;
			denise_hcounter &= 511;
			denise_hcounter_next++;
			denise_hcounter_next &= 511;
			denise_pixtotal++;
		}
		if (denise_pixtotal == 0) {
			internal_pixel_start_cnt = internal_pixel_cnt;
		}
		denise_hcounter = denise_hcounter_new;
		if (denise_accurate_mode) {
			denise_hcounter_cmp = denise_hcounter;
		}
		denise_cck++;
	}
}

static void clear_deferred_blank_row(int y)
{
	if (y < blankline_row_count) {
		blanklines[y] = {};
	}
}

static void get_line(int monid, int gfx_ypos, enum nln_how how, int lol_shift_prev)
{
	struct vidbuf_description *vidinfo = &adisplays[monid].gfxvidinfo;
	struct vidbuffer *vb = vidinfo->inbuffer;
	int eraselines = 0;

	xlinebuffer = NULL;
	xlinebuffer2 = NULL;
	xlinebuffer_genlock = NULL;
	denise_pixtotal_max_buf_1x = NULL;
	denise_pixtotal_max_buf_2x = NULL;
	denise_pixtotal_max_buf_4x = NULL;
	buf1 = NULL;
	buf2 = NULL;
	denise_pixtotal_totalmax = (denise_pixtotalv - denise_pixtotalskip_end) * 2;
	denise_pixtotal = -denise_pixtotalskip_start;
	denise_line_xshift = 0;

	if (!vb->locked) {
		denise_pixtotal_totalmax = -0x7fffffff;
		denise_pixtotal_max = denise_pixtotal_totalmax;
		return;
	}

	if (erase_next_draw) {
		denise_clear_blanks();
		// clear lines if mode height changed
		struct vidbuf_description* vidinfo = &adisplays[monid].gfxvidinfo;
		int l = 0;
		while (l < vb->inheight) {
			uae_u8 *b = get_row(vidinfo->inbuffer, l);
			memset(b, 0, vb->inwidth * vb->pixbytes);
			l++;
		}
		erase_next_draw = false;
	}

	if (how == nln_none) {
		return;
	}

	if (gfx_ypos >= 0 && gfx_ypos < vb->inheight) {
		denise_y_end = gfx_ypos + 1;
		switch (how)
		{
			case nln_lower_black_always:
				if (gfx_ypos + 1 < vb->inheight) {
					clear_deferred_blank_row(gfx_ypos + 1);
					setxlinebuffer(0, gfx_ypos + 1);
					memset(xlinebuffer, 0, vb->inwidth * vb->pixbytes);
				}
				break;
			case nln_upper_black_always:
				if (gfx_ypos > 0) {
					clear_deferred_blank_row(gfx_ypos - 1);
					setxlinebuffer(0, gfx_ypos - 1);
					memset(xlinebuffer, 0, vb->inwidth * vb->pixbytes);
				}
				break;
			case nln_doubled:
				if (gfx_ypos + 1 < vb->inheight) {
					clear_deferred_blank_row(gfx_ypos + 1);
					setxlinebuffer(0, gfx_ypos + 1);
					xlinebuffer2 = xlinebuffer;
					xlinebuffer2_start = xlinebuffer_start;
					xlinebuffer2_end = xlinebuffer_end;
					denise_y_end++;
				}
				break;
			case nln_nblack:
				if (gfx_ypos + 1 < vb->inheight) {
					clear_deferred_blank_row(gfx_ypos + 1);
					setxlinebuffer(0, gfx_ypos + 1);
					memset(xlinebuffer, 0, vb->inwidth * vb->pixbytes);
					denise_y_end++;
				}
				break;
			default:
				break;
		}
		clear_deferred_blank_row(gfx_ypos);
		setxlinebuffer(0, gfx_ypos);
		denise_line_xshift = linetoscr_x_adjust >> lts_hres_shift;
		denise_pixtotal -= denise_line_xshift;
	}

	denise_pixtotal *= 2;

	buf1 = (uae_u32*)xlinebuffer;
	if (!xlinebuffer2) {
		xlinebuffer2 = xlinebuffer;
		xlinebuffer2_start = xlinebuffer_start;
		xlinebuffer2_end = xlinebuffer_end;
	}
	buf2 = (uae_u32*)xlinebuffer2;
	buf_d = debug_bufx;
	gbuf = xlinebuffer_genlock;

	if (buf1) {
		for (int i = 0; i < lol_shift_prev; i++) {
			if (buf1 >= (uae_u32*)xlinebuffer_start && buf1 < (uae_u32*)xlinebuffer_end) {
				*buf1++ = DEBUG_LOL_COLOR;
				if (buf2) {
					*buf2++ = DEBUG_LOL_COLOR;
				}
				if (gbuf) {
					*gbuf++ = 0xff;
				}
				*buf_d++ = 0;
			} else {
				buf1++;
				if (buf2) {
					buf2++;
				}
				if (gbuf) {
					gbuf++;
				}
				buf_d++;
			}
			xlinebuffer += sizeof(uae_u32);
			xlinebuffer2 += sizeof(uae_u32);
			if (gbuf) {
				xlinebuffer_genlock += sizeof(uae_u8);
			}
		}
		if (denise_strlong_seen && currprefs.gfx_overscanmode < OVERSCANMODE_EXTREME) {
			if (!ecs_denise && !no_denise_lol) {
				int size = currprefs.gfx_overscanmode <= OVERSCANMODE_OVERSCAN ? 2 : 1;
				denise_pixtotal -= 4 * size;
			}
		}
	}

	set_pixtotal_max();
}

static void draw_denise_vsync(int erase)
{
	struct vidbuf_description *vidinfo = &adisplays[0].gfxvidinfo;
	struct vidbuffer *vb = vidinfo->inbuffer;

	if (denise_strlong_seen_delay <= 0) {
		if (!denise_strlong_seen && strlong_emulation) {
			int add = 1 << hresolution;
			strlong_emulation = false;
			write_log("STRLONG strobe emulation deactivated.\n");
			select_lts();
			denise_lol_shift_enable = false;
			denise_lol_shift_prev = add;
		}
		denise_strlong_seen = false;
	} else {
		denise_strlong_seen_delay--;
	}

	if (erase || center_y_erase) {
		// delay until next frame to prevent single black frame
		erase_next_draw = true;
		center_y_erase = false;
		resetfulllinestate();
	}
	denise_vsync_bpl_detect = true;

	if (denise_afterreset > 0) {
		denise_afterreset--;
	}
	sethresolution();
}

static void denise_draw_update(void)
{
	if (denise_max_planes != denise_planes) {
		int mp = denise_max_planes;
		denise_max_planes = denise_planes;
		if (mp > 4 && denise_bplfmode == 0 && denise_res > 0) {
			select_lts();
		}
		if (mp > 2 && denise_bplfmode == 0 && denise_res > 1) {
			select_lts();
		}
	}
	denise_max_odd_even = denise_odd_even;
}

static uae_u32 *buf1t;
static uae_u32 *buf2t;
static uae_u32 *bufdt;
static uae_u8 *bufg;

static blankline_state *deferred_blank_row(int y, const uae_u8 *row)
{
	if (!row || row == row_tmp8 || y < 0 || y >= MAX_BLANK_ROWS) {
		return nullptr;
	}
	blankline_row_count = std::max(blankline_row_count, y + 1);
	return &blanklines[y];
}

static void blank_row_edge(int y, blank_edge edge, int first, int end,
	uae_u8 *row, const uae_u8 *row_end, bool defer, bool genlock)
{
	const int width = addrdiff(row_end, row) / static_cast<int>(sizeof(uae_u32));
	first = std::max(first, 0);
	end = std::min(end, width);
	if (first >= end) {
		return;
	}
	if (defer) {
		if (auto *pending = deferred_blank_row(y, row)) {
			pending->edges[edge] = {first, end};
		}
		// The adapter can read both the RGB pixels and the source genlock
		// mask. The deferred writes affect only the presented RGB output.
		return;
	}
	memset(row + first * sizeof(uae_u32), blank_edge_color(edge), (end - first) * sizeof(uae_u32));
	if (genlock && xlinebuffer_genlock) {
		memset(xlinebuffer_genlock_start + first, 0xff, end - first);
	}
}

static void edgeblanking(int y, int hbstrt_offset, int hbstop_offset, int internal_pixel_start_cnt, bool strlong_seen, bool lol, int lol_shift_prev)
{
	if (hbstrt_offset < 0 || hbstop_offset < 0) {
		return;
	}
	int rshift = hresolution_inv;
	int hbstrt_offset2 = (hbstrt_offset - internal_pixel_start_cnt) >> rshift;
	int hbstop_offset2 = (hbstop_offset - internal_pixel_start_cnt) >> rshift;
	if (exthblankon_aga) {
		hbstrt_offset2 -= 2 >> rshift;
		hbstop_offset2 -= 2 >> rshift;
	}
	uae_u32 *hbstrt_ptr1 = buf1t && hbstrt_offset2 >= 0 ? buf1t + hbstrt_offset2 : NULL;
	uae_u32 *hbstrt_ptr2 = buf2t && hbstrt_offset2 >= 0 ? buf2t + hbstrt_offset2 : NULL;
	uae_u8 *hbstrt_gptr = bufg && hbstrt_offset2 >= 0 ? bufg + hbstrt_offset2 : NULL;
	// blank last pixel row if normal overscan mode, it might have NTSC artifacts
	if (strlong_seen && hbstrt_ptr1) {
		int add = 1 << hresolution;
		uae_u32 *ptre1 = buf1;
		uae_u32 *ptre2 = buf2;
		uae_u8 *ptrg = gbuf;
		if (no_denise_lol) {
			int padd = lol ? 0 : 2;
			uae_u32 *p1 = hbstrt_ptr1 - padd * add;
			uae_u32 *p2 = hbstrt_ptr2 - padd * add;
			uae_u8 *g = hbstrt_gptr - padd * add;
			for (int i = 0; i < add * 2; i++) {
				if (hbstrt_ptr1 && p1 < ptre1) {
					*p1++ = BLANK_COLOR_EDGE;
				}
				if (hbstrt_ptr2 && p2 < ptre2) {
					*p2++ = BLANK_COLOR_EDGE;
				}
				if (hbstrt_gptr && g < ptrg) {
					*g++ = 0xff;
				}
			}
			if (!lol) {
				hbstrt_offset -= (1 << RES_MAX) * 2;
			}
		} else if (!ecs_denise && currprefs.gfx_overscanmode <= OVERSCANMODE_OVERSCAN) {
			uae_u32 *p1 = hbstrt_ptr1 - lol_shift_prev;
			uae_u32 *p2 = hbstrt_ptr2 - lol_shift_prev;
			uae_u8 *g = hbstrt_gptr - lol_shift_prev;
			for (int i = 0; i < add * 2; i++) {
				if (hbstrt_ptr1 && p1 < ptre1) {
					*p1++ = BLANK_COLOR_EDGE;
				}
				if (hbstrt_ptr2 && p2 < ptre2) {
					*p2++ = BLANK_COLOR_EDGE;
				}
				if (hbstrt_gptr && g < ptrg) {
					*g++ = 0xff;
				}
			}
		} else if (aga_mode && currprefs.gfx_overscanmode <= OVERSCANMODE_OVERSCAN) {
			if (lol_shift_prev) {
				uae_u32 *p1 = (uae_u32*)xlinebuffer;
				uae_u32 *p2 = (uae_u32*)xlinebuffer2;
				uae_u8 *g = xlinebuffer_genlock;
				for (int i = 0; i < add; i++) {
					if (xlinebuffer && p1 < (uae_u32*)xlinebuffer_end) {
						*p1++ = BLANK_COLOR_EDGE;
					}
					if (xlinebuffer2 && p2 < (uae_u32*)xlinebuffer2_end) {
						*p2++ = BLANK_COLOR_EDGE;
					}
					if (xlinebuffer_genlock && g < xlinebuffer_genlock_end) {
						*g++ = 0xff;
					}
				}
			}
		}
	}

	if (hbstop_offset2 < 0 || currprefs.gfx_overscanmode >= OVERSCANMODE_EXTREME) {
		return;
	}
	const int left_width = denise_hblank_extra_left[1] - visible_left_border;
	const int right_width = visible_right_border - denise_hblank_extra_right[1];
	if (left_width <= 0 && right_width <= 0) {
		return;
	}

	const bool defer = denise_defer_blanks();
	if (!defer && specialmonitor_not_blanked() && adisplays[0].specialmonitoron) {
		return;
	}

	const int shift = strlong_seen && !lol && !no_denise_lol ? 1 << hresolution : 0;
	auto blank_edges = [&](int row_y, uae_u8 *row, const uae_u8 *row_end,
		const uae_u32 *draw_start, const uae_u32 *draw_end, bool genlock) {
		const auto *row_pixels = reinterpret_cast<const uae_u32 *>(row);
		const int first = addrdiff(draw_start, row_pixels);
		const int end = addrdiff(draw_end, row_pixels);
		const int left = first - hbstop_offset2 + shift;
		const int right = left + denise_hblank_extra_right[1] - visible_left_border;
		if (right_width > 0) {
			blank_row_edge(row_y, blank_tv_right, std::max(right, first), std::min(right + right_width, end),
				row, row_end, defer, genlock);
		}
		if (left_width > 0) {
			blank_row_edge(row_y, blank_tv_left, std::max(left, first), std::min(left + left_width, end),
				row, row_end, defer, genlock);
		}
	};
	if (buf1t && buf1) {
		blank_edges(y, xlinebuffer_start, xlinebuffer_end, buf1t, buf1, true);
	}
	if (buf2t && buf2 && xlinebuffer2_start != xlinebuffer_start) {
		blank_edges(y + 1, xlinebuffer2_start, xlinebuffer2_end, buf2t, buf2, false);
	}
}

static void blankline(void)
{
	if (xlinebuffer) {
		memset(xlinebuffer_start, DEBUG_TVOVERSCAN_V_GRAYSCALE, xlinebuffer_end - xlinebuffer_start);
		if (xlinebuffer2 && xlinebuffer != xlinebuffer2) {
			memset(xlinebuffer2_start, DEBUG_TVOVERSCAN_V_GRAYSCALE, xlinebuffer2_end - xlinebuffer2_start);
		}
		if (xlinebuffer_genlock) {
			memset(xlinebuffer_genlock_start, 0xff, xlinebuffer_genlock_end - xlinebuffer_genlock_start);
		}
	}
}

// Lines hidden by TV overscan are blanked after a video port adapter has
// decoded the frame, so the adapter still sees their control data.
// Returns true when the line was blanked immediately (no adapter active).
static bool markblankline(int pos, enum nln_how how)
{
	if (!denise_defer_blanks()) {
		blankline();
		return true;
	}
	if (xlinebuffer) {
		if (auto *row = deferred_blank_row(pos, xlinebuffer_start)) {
			row->whole = true;
		}
		if (how == nln_doubled && xlinebuffer2_start != xlinebuffer_start) {
			if (auto *row = deferred_blank_row(pos + 1, xlinebuffer2_start)) {
				row->whole = true;
			}
		}
	}
	return false;
}

static bool programmable_double_scan(void)
{
	// Guest timing is independent of the host output resolution.
	return (beamcon0 & BEAMCON0_VARBEAMEN) && htotal <= 164 && vtotal >= 350;
}

static void draw_denise_line(int gfx_ypos, enum nln_how how, uae_u32 linecnt, int startpos, int startcycle, int endcycle, int skip_start, int skip_end, int dtotal,
	int calib_start, int calib_len, bool lol, int hdelay, bool blanked, uae_s8 borderline, bool finalseg, struct linestate *ls)
{
#ifdef AMIBERRY
	dmabuf_surface_reclaim();
#endif
	bool fullline = false;

	if (startcycle == 0) {
		denise_pixtotalv = dtotal;
		denise_pixtotalskip_start = skip_start;
		denise_pixtotalskip_end = skip_end;
		denise_linecnt = linecnt;
		denise_hdelay = hdelay;
		denise_startpos = startpos;

		if (denise_spr_nr_armed == 0 && denise_spr_nr_armeds == 0 && sprite_lts_selected) {
			select_lts();
		}
	}

	denise_cck = startcycle;
	denise_endcycle = endcycle;

	denise_draw_update();

	if (fullline) {
		denise_pixtotalv = denise_endcycle;
		buf1 = debug_buf;
		buf2 = debug_buf;
	}

	if (startcycle == 0) {
		get_line(0, gfx_ypos, how, denise_lol_shift_prev);

		//write_log("# %d %d\n", gfx_ypos, vpos);

		denise_hcounter_prev = -1;
		hbstrt_offset = -1;
		hbstop_offset = -1;
		hstrt_offset = -1;
		hstop_offset = -1;
		bpl1dat_trigger_offset = -1;
		internal_pixel_cnt = 0;
		internal_pixel_start_cnt = 0;

		buf1t = buf1;
		buf2t = buf2;
		bufdt = buf_d;
		bufg = gbuf;
	}

	bool line_is_blanked = false;
	bool hiddenblank = this_line->linear_vpos >= denise_vblank_extra_bottom[1] || this_line->linear_vpos < denise_vblank_extra_top[1];
	diw_disable = borderline > 0;

	if ((denise_pixtotal_max == -0x7fffffff && denise_vsync_bpl_detect) || blanked || borderline < 0) {

		// don't draw vertical blanking if not ultra extreme overscan
		if (denise_pixtotal_max == -0x7fffffff && denise_vsync_bpl_detect) {
			internal_pixel_cnt = -30000;
		}
		line_is_blanked = true;
		while (denise_cck < denise_endcycle) {
			// start drawing normally if BPLDAT1 gets written to, even if line is blanked
			if (!denise_vsync_bpl_detect) {
				while (denise_cck < denise_endcycle) {
					lts();
					lts_changed = false;
				}
				break;
			}
			while (denise_cck < denise_endcycle) {
				do_denise_cck(denise_linecnt, denise_startpos, denise_cck);
				if (lts_changed || !denise_vsync_bpl_detect) {
					break;
				}
				if (aga_mode) {
					for (int h = 0; h < 2 ;h++) {
						denise_cycle_half = h;
						if (h) {
							denise_hcounter_next = denise_hcounter_new;
						}
						if (checkhorizontal1_aga(denise_hcounter, denise_hcounter_next, h)) continue;
						flush_null();
#ifdef DEBUGGER
						*debug_dma_dhpos_odd = denise_hcounter;
#endif
						denise_hcounter_cmp++;
						denise_hcounter_cmp &= 511;
						denise_hcounter++;
						denise_hcounter &= 511;
						denise_hcounter_next++;
						denise_hcounter_next &= 511;
						denise_pixtotal++;
					}
				} else {
					for (int h = 0; h < 2 ;h++) {
						denise_cycle_half = h;
						if (h) {
							denise_hcounter_next = denise_hcounter_new;
						}
						if (checkhorizontal1_ecs(denise_hcounter, denise_hcounter_next, h)) continue;
						flush_null();
#ifdef DEBUGGER
						*debug_dma_dhpos_odd = denise_hcounter;
#endif
						denise_hcounter_cmp++;
						denise_hcounter &= 511;
						denise_hcounter++;
						denise_hcounter &= 511;
						denise_hcounter_next++;
						denise_hcounter_next &= 511;
						denise_pixtotal++;
					}
				}
				denise_hcounter = denise_hcounter_new;
				if (denise_accurate_mode) {
					denise_hcounter_cmp = denise_hcounter;
				}
				denise_cck++;
			}
			lts_changed = false;
		}

		blankline();

		last_bpl_pix = 0;
		setlasthamcolor();

	} else {

		// visible line
		if (denise_spr_nr_armed) {
			spr_nearest();
		}

		while (denise_cck < denise_endcycle) {
			lts();
			lts_changed = false;
		}

		if (!finalseg) {
			return;
		}

		// currprefs.gfx_overscanmode < OVERSCANMODE_BROADCAST: hide OCS Denise blanking start/end bug.
		if (denise_vblank_ocs_prev && currprefs.gfx_overscanmode < OVERSCANMODE_BROADCAST) {
			blankline();
		} else if (hiddenblank) {
			markblankline(gfx_ypos, how);
		}

#if 0
		static int testtoggle[1000];
		testtoggle[gfx_ypos]++;
		if (testtoggle[gfx_ypos] >= 100) {
			testtoggle[gfx_ypos] = 0;
		}
		uae_u32 cc = testtoggle[gfx_ypos] < 30 ? 0xff00 : (testtoggle[gfx_ypos] < 60 ? 0xff : 0xff0000);
		for (int i = 0; i < 8; i++) {
			if (buf1) {
				buf1t[i] ^= cc;
				if (buf1t != buf2t) {
					buf2t[i] ^= cc;
				}
			}
		}
#endif

		edgeblanking(gfx_ypos, hbstrt_offset, hbstop_offset, internal_pixel_start_cnt, denise_strlong_seen, lol, denise_lol_shift_prev);

		if (currprefs.display_calibration && xlinebuffer) {
			emulate_black_level_calibration(buf1t, buf2t, bufdt, denise_endcycle, calib_start, calib_len);
		}
	}

	static int overflow_warned = 100;
	if (buf1) {
		if ((uae_u8*)buf1 > xlinebuffer_end) {
			if (overflow_warned >= 0) {
				write_log("*** Render overflow1 %d\n", static_cast<int>(buf1 - (uae_u32 *)xlinebuffer_start));
			}
			overflow_warned--;
		}
	}
	if (buf2) {
		if ((uae_u8*)buf2 > xlinebuffer2_end) {
			if (overflow_warned >= 0) {
				write_log("*** Render overflow2 %d\n", static_cast<int>(buf2 - (uae_u32*)xlinebuffer2_start));
			}
			overflow_warned--;
		}
	}

	if (ls) {
		ls->hstrt_offset = hstrt_offset;
		ls->hstop_offset = hstop_offset;
		ls->hbstrt_offset = hbstrt_offset;
		ls->hbstop_offset = hbstop_offset;
		ls->bpl1dat_trigger_offset = bpl1dat_trigger_offset;
		ls->internal_pixel_cnt = internal_pixel_cnt;
		ls->internal_pixel_start_cnt = internal_pixel_start_cnt;
		ls->blankedline = 0;
		ls->strlong_seen = denise_strlong_seen;
		ls->lol_shift_prev = denise_lol_shift_prev;
		ls->vb = denise_vblank_active;
		ls->lol = lol;
	}

	if (internal_pixel_cnt > 0) {
		frame_internal_pixel_cnt = internal_pixel_cnt;
		// unshifted origin: undo this line's centering shift (one shift unit is one CCK of internal pixels).
		// Lines shifted right past the skipped start never latch an origin and are ignored.
		if (internal_pixel_start_cnt > 0) {
			frame_internal_pixel_start_cnt = internal_pixel_start_cnt - denise_line_xshift * (1 << (RES_MAX + 1));
		}
		// Measure blanking once per complete line, excluding vertical blanking.
		if (finalseg && !denise_vblank_active) {
			linear_denise_frame_hbstrt = hbstrt_offset + (hbstrt_offset >= 0 ? (denise_strlong_seen ? lol * 8 : 0) : 0);
			linear_denise_frame_hbstop = hbstop_offset;
			if (linear_denise_frame_hbstrt >= 0 && linear_denise_frame_hbstop >= 0) {
				if (!denise_hbstrt_relative_cnt || linear_denise_frame_hbstop < linear_denise_frame_hbstop_min) {
					linear_denise_frame_hbstop_min = linear_denise_frame_hbstop;
				}
				denise_hbstrt_relative_cnt++;
				linear_denise_frame_hbstrt_total += linear_denise_frame_hbstrt;
				linear_denise_frame_hbstop_total += linear_denise_frame_hbstop;
			}
		}

		if (finalseg && denise_hbstrt_relative_cnt > 0 && (denise_vblank_active || denise_hbstrt_relative_cnt > maxvpos_display)) {
			int start = linear_denise_frame_hbstrt_total / denise_hbstrt_relative_cnt;
			int end = linear_denise_frame_hbstop_total / denise_hbstrt_relative_cnt;
			if (start > end) {
				start -= internal_pixel_cnt + (denise_strlong_seen ? lol * 8 : 0);
			}

			if (programmable_double_scan()) {
				// Fixed blanking on some lines must not crop picture pixels on
				// lines with an earlier programmed blanking end. Capture one
				// CCK before the earliest end, subject to the sync clamp.
				end = linear_denise_frame_hbstop_min - (1 << CCK_SHRES_SHIFT);
			}
			start += linear_denise_strobe_offset + 2 * 8;
			end += linear_denise_strobe_offset + 2 * 8;
			if (start != linear_denise_frame_hbstrt_sel || end != linear_denise_frame_hbstop_sel) {
				linear_denise_frame_hbstrt_sel = start;
				linear_denise_frame_hbstop_sel = end;
				denise_blanking_changed = true;
			}
			denise_hbstrt_relative_cnt = 0;
			linear_denise_frame_hbstrt_total = 0;
			linear_denise_frame_hbstop_total = 0;
		}
	}

	if (refresh_indicator_buffer && buf1t) {
		static const int refresh_indicator_colors[] = { 0x777, 0x0f0, 0x00f, 0xff0, 0xf0f };
		const int indicator_width = 16;
		int yadjust = currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA ? minfirstline_linear << currprefs.gfx_vresolution : 0;
		int lineno = gfx_ypos;
		int w = addrdiff(buf1, buf1t) - indicator_width;
		if (w > 0) {
			if (w > MAX_PIXELS_PER_LINE) {
				w = MAX_PIXELS_PER_LINE;
			}
			if (lineno >= 0 && lineno < refresh_indicator_height) {
				void *p = refresh_indicator_buffer + lineno * MAX_PIXELS_PER_LINE * sizeof(uae_u32);
				void *ps = buf1t + indicator_width;
				if (!memcmp(p, ps, w * sizeof(uae_u32))) {
					if (refresh_indicator_changed[lineno] != 0xff) {
						refresh_indicator_changed[lineno]++;
						if (refresh_indicator_changed[lineno] > refresh_indicator_changed_prev[lineno]) {
							refresh_indicator_changed_prev[lineno] = refresh_indicator_changed[lineno];
						}
					}
				} else {
					memcpy(p, ps, w * sizeof(uae_u32));
					if (refresh_indicator_changed[lineno] != refresh_indicator_changed_prev[lineno]) {
						refresh_indicator_changed_prev[lineno] = 0;
					}
					refresh_indicator_changed[lineno] = 0;
				}
			}

			uae_u8 pixel = refresh_indicator_changed_prev[lineno];
			int color1 = 0;
			int color2 = 0;
			if (pixel <= 4) {
				color1 = color2 = refresh_indicator_colors[pixel];
			} else if (pixel <= 8) {
				color2 = refresh_indicator_colors[pixel - 5];
			}
			for (int x = 0; x < 8; x++) {
				buf1t[x] = xcolors[color1];
				if (buf2t) {
					buf2t[x] = xcolors[color1];
				}
			}
			for (int x = 8; x < 16; x++) {
				buf1t[x] = xcolors[color2];
				if (buf2t) {
					buf2t[x] = xcolors[color2];
				}
			}
		}
	}

	if (!line_is_blanked && denise_planes > 0) {
		resolution_count[denise_res]++;
	}
	lines_count++;
	denise_vblank_ocs_prev = false;
}

bool denise_get_hbstate(bool clear)
{
	bool v = denise_blanking_changed;
	if (clear) {
		denise_blanking_changed = false;
	}
	return v;
}

bool denise_get_hboffsets(int *hbs, int *hbe, int *hblen, int *total)
{
	if (denise_afterreset && !programmable_double_scan()) {
		// hardwired defaults (hardcoded to allow correct positioning immediate after reset)
		if (!exthblanken) {
			int t = 1816;
			if (!ecs_denise) {
				*hbs = 1728 - t;
				*hbe = 224;
			} else {
				*hbs = 1732 - t;
				*hbe = 224;
			}
			*hbs += 4 * 8;
			*hbe += 4 * 8;
			*hblen = (*hbe) - (*hbs);
			*total = t;
			return true;
		}
	}
	if (linear_denise_frame_hbstop_sel <= 0) {
		// no hblank detected
		*hbs = -1;
		*hbe = -1;
		*hblen = 0;
		*total = frame_internal_pixel_cnt;
		return true;
	}
	int len = linear_denise_frame_hbstop_sel - linear_denise_frame_hbstrt_sel;
	*hbs = linear_denise_frame_hbstrt_sel;
	*hbe = linear_denise_frame_hbstop_sel;
	*hblen = len;
	*total = frame_internal_pixel_cnt;
	return true;
}

// optimized drawing routines
#include "linetoscr_common.cpp"
#include "linetoscr_ocs_ecs.cpp"
#include "linetoscr_ocs_ecs_genlock.cpp"
#include "linetoscr_ocs_ecs_ntsc.cpp"
#include "linetoscr_ocs_ecs_ntsc_genlock.cpp"
#include "linetoscr_aga_fm0.cpp"
#include "linetoscr_aga_fm1.cpp"
#include "linetoscr_aga_fm2.cpp"
#include "linetoscr_aga_fm0_genlock.cpp"
#include "linetoscr_aga_fm1_genlock.cpp"
#include "linetoscr_aga_fm2_genlock.cpp"
#include "linetoscr_ecs_shres.cpp"
#include "linetoscr_ecs_fast.cpp"
#include "linetoscr_aga_fast.cpp"
#include "linetoscr_ecs_genlock_fast.cpp"
#include "linetoscr_aga_genlock_fast.cpp"

// select linetoscr routine
static void select_lts(void)
{
	LINETOSRC_FUNC lts_old = lts;

	bool samecycle = denise_hcounter == denise_hcounter_prev;
	int bm = bplmode_new;
	// if plane count decreases mid-scanline, old data in higher plane count shifters must be still shifted out.
	if (denise_planes > denise_max_planes) {
		denise_max_planes = denise_planes;
	}
	if (denise_bplfmode == 0 && denise_res > 0 && denise_max_planes > 4) {
		denise_max_planes = 4;
	}
	if (denise_bplfmode == 0 && denise_res > 1 && denise_max_planes > 2) {
		denise_max_planes = 2;
	}
	if (denise_bplfmode == 1 && denise_res > 1 && denise_max_planes > 4) {
		denise_max_planes = 4;
	}
	if (denise_max_planes > 6 && (bm == CMODE_EXTRAHB || bm == CMODE_EXTRAHB_ECS_KILLEHB)) {
		denise_max_planes = 6;
	}
	if (denise_max_planes == 7 && bm == CMODE_HAM) {
		denise_max_planes = 6;
	}
	denise_odd_even = bplcon1_shift_full[0] != bplcon1_shift_full[1];
	if (denise_odd_even) {
		denise_max_odd_even = denise_odd_even;
	}
	if (!denise_odd_even) {
		bplshiftcnt[1] = bplshiftcnt[0];
	}
	hresolution_add = 1 << hresolution;

	if (denise_max_planes <= 4 && bm == CMODE_HAM) {
		bm = CMODE_NORMAL;
	}
	if (denise_max_planes <= 5 && (bm == CMODE_EXTRAHB || bm == CMODE_EXTRAHB_ECS_KILLEHB)) {
		bm = CMODE_NORMAL;
	}

	lts_hres_shift = hresolution;

	if (aga_mode) {

		int spr = 0;
		if (denise_spr_nr_armed || denise_spr_nr_armeds || samecycle) {
			spr = 1;
		}
		sprite_lts_selected = spr;
		if (need_genlock_data) {
			int planes = denise_max_planes > 4 ? 1 : 0;
			int oddeven = denise_max_odd_even ? 1 : 0;
			int idx = (oddeven) + (bm * 2) + (planes * 2 * 5) + (spr * 2 * 5 * 2) + (denise_res * 2 * 5 * 2 * 2) + (hresolution * 2 * 5 * 2 * 2 * 3) + (bpldat_fmode * 2 * 5 * 2 * 2 * 3 * 3);
			if (currprefs.gfx_lores_mode) {
				lts = linetoscr_aga_genlock_funcs_filtered[idx];
				if (!lts) {
					lts = linetoscr_aga_genlock_funcs[idx];
				}
			} else {
				lts = linetoscr_aga_genlock_funcs[idx];
			}
		} else {
			int planes = denise_max_planes > 0 ? (denise_max_planes - 1) / 2 : 0;
			int oddeven = denise_max_odd_even ? 1 : 0;
			int idx = (oddeven) + (bm * 2) + (planes * 2 * 5) + (spr * 2 * 5 * 4) + (denise_res * 2 * 5 * 4 * 2) + (hresolution * 2 * 5 * 4 * 2 * 3) + (bpldat_fmode * 2 * 5 * 4 * 2 * 3 * 3);
			if (currprefs.gfx_lores_mode) {
				lts = linetoscr_aga_funcs_filtered[idx];
				if (!lts) {
					lts = linetoscr_aga_funcs[idx];
				}
			} else {
				lts = linetoscr_aga_funcs[idx];
			}
		}

	} else if (denise_ecsshres) {

		sprite_lts_selected = 1;
		if (hresolution == RES_LORES) {
			lts = lts_null;
		} else {
			int oddeven = denise_max_odd_even ? 1 : 0;
			int idx = hresolution * 2 + oddeven;
			if (hresolution == RES_HIRES && currprefs.gfx_lores_mode) {
				if (need_genlock_data) {
					lts = oddeven ? lts_ecs_shres_n1_dhires_genlock_filtered : lts_ecs_shres_n0_dhires_genlock_filtered;
				} else {
					lts = oddeven ? lts_ecs_shres_n1_dhires_filtered : lts_ecs_shres_n0_dhires_filtered;
				}
			} else {
				if (need_genlock_data) {
					lts = linetoscr_ecs_shres_genlock_funcs[idx];
				} else {
					lts = linetoscr_ecs_shres_funcs[idx];
				}
			}
		}

	} else {

		int spr = 0;
		if (denise_spr_nr_armed || denise_spr_nr_armeds || samecycle) {
			spr = 1;
		}
		sprite_lts_selected = spr;
		if (need_genlock_data) {
			int oddeven = denise_max_odd_even;
			int idx = (oddeven) + (bm * 2) + (spr * 2 * 4) + (denise_res * 2 * 4 * 2) + (hresolution * 2 * 4 * 2 * 2);
			lts = strlong_emulation ? linetoscr_ecs_ntsc_genlock_funcs[idx] : linetoscr_ecs_genlock_funcs[idx];
		} else {
			int planes;
			switch (denise_max_planes)
			{
				case 0:
				case 1:
				case 2:
				planes = 0;
				break;
				case 3:
				case 4:
				planes = 1;
				break;
				case 5:
				planes = 2;
				break;
				default:
				if (bplehb_eke) {
					planes = 2;
				} else {
					planes = 3;
				}
				break;
			}
			int oddeven = denise_max_odd_even;
			int idx = (oddeven) + (bm * 2) + (planes * 2 * 4) + (spr * 2 * 4 * 4) + (denise_res * 2 * 4 * 4 * 2) + (hresolution * 2 * 4 * 4 * 2 * 2);
			if (currprefs.gfx_lores_mode) {
				lts = strlong_emulation ? linetoscr_ecs_ntsc_funcs_filtered[idx] : linetoscr_ecs_funcs_filtered[idx];
				if (!lts) {
					lts = strlong_emulation ? linetoscr_ecs_ntsc_funcs[idx] : linetoscr_ecs_funcs[idx];
				}
			} else {
				lts = strlong_emulation ? linetoscr_ecs_ntsc_funcs[idx] : linetoscr_ecs_funcs[idx];
			}
		}

	}

	if (lts_old != lts) {
		lts_changed = true;
	}
	lts_request = false;
	denise_hcounter_prev = denise_hcounter;

	set_pixtotal_max();
}

STATIC_INLINE uae_u8 getbpl_aga(void)
{
	uae_u8 pix = getbpl8_64();
	return pix;
}

static inline void shift_aga_bitplanes(void)
{
	if (denise_bplfmode64) {
		shiftbpl8_64();
	} else {
		shiftbpl8_32();
	}
}

static inline void advance_aga_bitplanes(int cnt, int shift_size)
{
	if (!denise_odd_even) {
		bplshiftcnt[0] += shift_size;
		if (bplshiftcnt[0] >= 4) {
			bplshiftcnt[0] = 0;
			shift_aga_bitplanes();
			loaded_pix = getbpl_aga();
		}
	} else {
		bplshiftcnt[0] += shift_size;
		if (bplshiftcnt[0] >= 4) {
			bplshiftcnt[0] = 0;
			if (denise_bplfmode64) {
				shiftbpl8e_64();
			} else {
				shiftbpl8e_32();
			}
			loaded_pix = getbpl_aga();
		}
		bplshiftcnt[1] += shift_size;
		if (bplshiftcnt[1] >= 4) {
			bplshiftcnt[1] = 0;
			if (denise_bplfmode64) {
				shiftbpl8o_64();
			} else {
				shiftbpl8o_32();
			}
			loaded_pix = getbpl_aga();
		}
	}

	const int dhv = cnt & bplcon1_shift_mask_full;
	if (!denise_odd_even) {
		if (bpldat_copy[0] && dhv == bplcon1_shift_full[0]) {
			copybpl8_64();
			bplshiftcnt[0] = 0;
			loaded_pix = getbpl_aga();
		}
	} else {
		if (bpldat_copy[0] && dhv == bplcon1_shift_full[0]) {
			copybpl8e_64();
			bplshiftcnt[0] = 0;
			loaded_pix = getbpl_aga();
		}
		if (bpldat_copy[1] && dhv == bplcon1_shift_full[1]) {
			copybpl8o_64();
			bplshiftcnt[1] = 0;
			loaded_pix = getbpl_aga();
		}
	}
}

#if defined(__GNUC__)
__attribute__((always_inline))
#endif
static inline void advance_aga_bitplane_burst(int cnt)
{
	constexpr int slots = 1 << RES_SUPERHIRES;
	bool split_no_reload = denise_odd_even && denise_res_size == 1;
	if (split_no_reload) {
		for (int parity = 0; parity < 2; ++parity) {
			if (bpldat_copy[parity]
				&& ((bplcon1_shift_full[parity] - cnt) & bplcon1_shift_mask_full) < slots) {
				split_no_reload = false;
				break;
			}
		}
	}
	if (split_no_reload) {
		const int even_at = slots - 1 - bplshiftcnt[0];
		const int odd_at = slots - 1 - bplshiftcnt[1];
		const int first_at = std::min(even_at, odd_at);
		const int last_at = std::max(even_at, odd_at);
		const auto before = loaded_pix;
		uae_u8 first;
		if (even_at == odd_at) {
			shift_aga_bitplanes();
			first = loaded_pix = getbpl_aga();
		} else {
			const auto mask = denise_bplfmode64 ? ~uae_u64{0} : ~(uae_u64{1} << 31);
			const int first_parity = even_at < odd_at ? 0 : 1;
			unsigned early = 0, late = 0;
			// Each parity shifts once. Gather both post-edge pixels in
			// one pass, including the still-unshifted parity at the first edge.
			for (int plane = 0; plane < 8; ++plane) {
				const auto data = bplxdat3_64[plane];
				const unsigned shifted = (data >> 62) & 1;
				const unsigned previous = data >> 63;
				early |= ((plane & 1) == first_parity ? shifted : previous) << plane;
				late |= shifted << plane;
				bplxdat3_64[plane] = (data & mask) << 1;
			}
			first = early;
			loaded_pix = late;
		}
		if (!last_at) {
			std::memset(loaded_pixs, loaded_pix, slots);
			return;
		}
		for (int i = 0; i < slots; ++i) {
			loaded_pixs[i] = i >= last_at ? loaded_pix : i >= first_at ? first : before;
		}
		return;
	}
	if (denise_odd_even || denise_res_size != 1) {
		for (int i = 0; i < slots; ++i) {
			advance_aga_bitplanes(cnt + i, denise_res_size);
			loaded_pixs[i] = loaded_pix;
		}
		return;
	}

	// Lo-res planes with one phase shift once per half-cycle. A latch
	// reload, if present, cancels any shift *after* its sample. At the
	// same sample the shift still runs first (the reload may copy fewer planes).
	const int shift_at = slots - 1 - bplshiftcnt[0];
	int copy_at = slots;
	if (bpldat_copy[0]) {
		const int delta = bplcon1_shift_full[0] - (cnt & bplcon1_shift_mask_full);
		if (static_cast<unsigned int>(delta) < slots) {
			copy_at = delta;
		}
	}
	const uae_u8 before = loaded_pix;
	uae_u8 shifted = before;
	if (shift_at <= copy_at) {
#if defined(HAVE_NEON) && defined(__aarch64__) && defined(__AARCH64EL__)
		if (copy_at == slots && shift_at < copy_at) {
			uint8x16x4_t data;
			for (int pair = 0; pair < 4; ++pair) {
				data.val[pair] = vld1q_u8(reinterpret_cast<const uint8_t*>(bplxdat3_64 + pair * 2));
			}
			if (denise_bplfmode64) {
				for (int pair = 0; pair < 4; ++pair) {
					data.val[pair] = vreinterpretq_u8_u64(vshlq_n_u64(vreinterpretq_u64_u8(data.val[pair]), 1));
				}
			} else {
				// Separate 32-bit lanes discard bit31 instead of carrying it into bit32.
				for (int pair = 0; pair < 4; ++pair) {
					data.val[pair] = vreinterpretq_u8_u32(vshlq_n_u32(vreinterpretq_u32_u8(data.val[pair]), 1));
				}
			}
			for (int pair = 0; pair < 4; ++pair) {
				vst1q_u8(reinterpret_cast<uint8_t*>(bplxdat3_64 + pair * 2), data.val[pair]);
			}
			const uint8x8_t msb_bytes = { 7, 15, 23, 31, 39, 47, 55, 63 };
			const uint8x8_t weights = { 1, 2, 4, 8, 16, 32, 64, 128 };
			const uint8x8_t msbs = vqtbl4_u8(data, msb_bytes);
			const uint8x8_t bits = vreinterpret_u8_s8(vshr_n_s8(vreinterpret_s8_u8(msbs), 7));
			shifted = vaddv_u8(vand_u8(bits, weights));
		} else
#endif
		{
			shift_aga_bitplanes();
			if (shift_at != copy_at) {
				shifted = getbpl_aga();
			}
		}
	}
	if (copy_at < slots) {
		copybpl8_64();
		loaded_pix = getbpl_aga();
		bplshiftcnt[0] = slots - 1 - copy_at;
	} else {
		loaded_pix = shifted;
	}
	if ((!shift_at && copy_at == slots) || !copy_at) {
		std::memset(loaded_pixs, loaded_pix, slots);
		return;
	}
	for (int i = 0; i < slots; ++i) {
		loaded_pixs[i] = i >= copy_at ? loaded_pix : i >= shift_at ? shifted : before;
	}
}

static inline void emit_aga_subpixel(int h, int slot, int cnt, int filter_previous)
{
	const int row = h ^ lol;
	uae_u32 colour = dtbuf[row][slot];
	if (filter_previous >= 0) {
		colour = filter_pixel(colour, dtbuf[row][filter_previous]);
	}
#ifdef DEBUGGER
	if (decode_specials_debug) {
		colour = decode_denise_specials_debug(colour, cnt);
	}
#endif
	*buf1++ = colour;
	*buf2++ = colour;
	if (gbuf) {
		*gbuf++ = dtgbuf[row][slot];
	}
}

static inline void finish_aga_subpixel_half(void)
{
	sprites_hidden = sprites_hidden2;
#ifdef DEBUGGER
	*debug_dma_dhpos_odd = denise_hcounter;
#endif
	denise_pixtotal++;
	denise_hcounter_cmp = (denise_hcounter_cmp + 1) & 511;
	denise_hcounter = (denise_hcounter + 1) & 511;
	denise_hcounter_next = (denise_hcounter_next + 1) & 511;
	if (!denise_odd_even) {
		bplshiftcnt[1] = bplshiftcnt[0];
	}
}

// AGA rendering with register or beam events inside the half-cycle.
static void lts_unaligned_aga(int cnt, int cnt_next, int h)
{
	if (!denise_odd_even) {
		bplshiftcnt[1] = bplshiftcnt[0];
	}

	if (cnt_next == denise_hbstrt_lores) {
		do_hbstrt(cnt);
	}
	if (cnt_next == denise_hbstop_lores) {
		do_hbstop(cnt);
	}
	cnt <<= 2;
	cnt_next <<= 2;

	int dpixcnt = 0;
	int xshift = 0;
	int advance = denise_res_size;
	if (!aga_subpixel_collisions()) {
		if (denise_res > hresolution) {
			xshift = RES_SUPERHIRES - denise_res;
		} else {
			xshift = hresolution_inv;
			advance <<= xshift;
		}
	}
	const int xadd = 1 << xshift;
	for (int i = 0; i < (1 << RES_MAX); i += xadd) {
		if (i == 2 || !hresolution) {
			if (!h) {
				do_aga_unaligned0();
			} else {
				do_aga_unaligned1(cnt);
			}
		}

		if (cnt == denise_hstrt) {
			do_hstrt_aga(cnt);
		}
		if (cnt == denise_hstop) {
			do_hstop_aga(cnt);
		}
		if (cnt_next == denise_phbstrt) {
			do_phbstrt_aga(cnt);
		}
		if (cnt_next == denise_phbstop) {
			do_phbstop_aga(cnt);
		}
		if (!exthblankon_aga && cnt_next == denise_strlong_hd) {
			copy_strlong();
		}
		matchsprites_aga(cnt);

		uae_u8 pix = 0;
		uae_u32 colour = BLANK_COLOR;
		uae_u8 gpix = 0xff;
		if (!denise_blank_active) {
			// Border blank starts and ends one super-hires sample early.
			colour = cnt == denise_brdstop && !denise_hdiw && bpl1dat_trigger
				&& cnt + 1 == denise_hstrt ? denise_colors.acolors[0] : bordercolor;
			gpix = 0;
			if (denise_hdiw && bpl1dat_trigger) {
				pix = loaded_pixs[i];
				clxdat |= bplcoltable[pix];
				colour = decode_pixel_aga(pix);
				gpix = pix;
				if (cnt == denise_brdstrt) {
					colour = fullblack;
				}
			}
			last_bpl_pix = pix;
		}

		advance_aga_bitplanes(cnt, advance);
		loaded_pixs[i] = loaded_pix;

		if (denise_spr_nr_armeds) {
			const auto sv = denise_render_sprites_aga(xadd);
			if (sv && !denise_blank_active && !sprites_hidden) {
				const auto spix = denise_render_sprites_aga(pix, sv);
				if (spix) {
					colour = denise_colors.acolors[spix];
					gpix = spix;
				}
			}
		}
		dtbuf[h][i] = colour;
		dtgbuf[h][i] = gpix;

		const int dpixcnt_add = hresolution_add << xshift;
		if (buf1 && denise_pixtotal >= 0 && buf1 < denise_pixtotal_max_buf_1x) {
			if (currprefs.gfx_lores_mode && dpixcnt_add == 2) {
				if (hresolution_inv == 2 && i == 2) {
					emit_aga_subpixel(h, i, cnt, 0);
				} else if (hresolution_inv == 1 && (i == 1 || i == 3)) {
					emit_aga_subpixel(h, i, cnt, i - 1);
				}
			} else if (!dpixcnt) {
				emit_aga_subpixel(h, i, cnt, -1);
			}
		}

		dpixcnt = (dpixcnt + dpixcnt_add) & ((1 << RES_SUPERHIRES) - 1);
		cnt += xadd;
		cnt_next += xadd;
		internal_pixel_cnt += xadd;
	}

	finish_aga_subpixel_half();
}

#ifdef AMIBERRY
struct AgaStableSample {
	uae_u32 colour;
	uae_u8 genlock, sprite;
};

static inline AgaStableSample finish_aga_stable_sample(uae_u8 pix, uae_u8 sprite, bool blank, bool bitplanes, bool ham)
{
	const auto colour = sprite ? denise_colors.acolors[sprite]
		: bitplanes && !ham ? decode_pixel_aga(pix) : blank ? BLANK_COLOR : bordercolor;
	const uae_u8 genlock = sprite ? sprite : blank ? 0xff : pix;
	return {colour, genlock, sprite};
}

static inline AgaStableSample compose_aga_stable_sample(uae_u8 pix, uae_u32 sv, bool blank, bool bitplanes, bool ham)
{
	uae_u8 sprite = 0;
	if (sv) {
		// Priority and host sprite masks affect colour, not raw collisions.
		denise_collide_sprites(pix, sv);
		sprite = denise_sprite_colour(pix, sv);
	}
	return finish_aga_stable_sample(pix, sprite, blank, bitplanes, ham);
}

static inline uae_u8 denise_single_sprite_colour_aga(uae_u8 pix, int num, int raw)
{
	const int* shifts = bpldualpf ? (bpldualpfpri ? dblpf_ms2 : dblpf_ms1) : dblpf_ms;
	const int shift = shifts[pix];
	// Shift by 16 twice when neither playfield is opaque, as in the
	// generic compositor. Restrict its mask to the known sprite's bits.
	const auto priority = (plf_sprite_mask >> shift) >> shift;
	const auto mask = magic_sprite_mask & debug_sprite_mask & ~priority;
	const int pixel = raw & (mask >> (num * 2));
	if (!pixel) {
		return 0;
	}

	const int even = num & ~1;
	const int odd = num & 1;
	if (dspr[even].attached) {
		return sbasecol[1] + (pixel << (odd * 2));
	}
	return sbasecol[odd] + even * 2 + pixel;
}

static NOINLINE void lts_aga_stable_hires_samples(int cnt, int h, int start, uae_u32 packed_bpl,
	bool blank, bool bitplanes, bool visible_sprites)
{
	constexpr int slots = 1 << RES_SUPERHIRES;
	uae_u8 bpl[slots];
	std::memcpy(bpl, &packed_bpl, sizeof bpl);

	// There are no beam or register changes in this half. Capture every raw
	// sprite sample and run its shifter/crop events before composing colours.
	uae_u32 sprites[slots];
	uae_u64 events;
	if (denise_sprite_burst_aga(sprites, events)) {
		for (int i = 0; events; ++i) {
			internal_pixel_cnt = start + i;
			denise_sprite_burst_events_aga(events, internal_pixel_cnt);
		}
	} else if (!denise_spr_nr_armeds && aga_sprite_half_without_match()) {
		denise_spr_nearestcnt -= slots;
		std::memset(sprites, 0, sizeof sprites);
	} else {
		for (int i = 0; i < slots; ++i) {
			internal_pixel_cnt = start + i;
			matchsprites_aga(cnt + i);
			sprites[i] = denise_spr_nr_armeds ? denise_render_sprites_aga(1) : 0;
		}
	}

	const bool ham = bitplanes && bplmode == CMODE_HAM;
	uae_u32 previous_sprite = 0;
	int previous_bpl = -1;
	AgaStableSample sample{};
	uae_u32 bplcollisions = 0;
	int first_sprite = slots, last_sprite = 0;
	for (int i = 0; i < slots; ++i) {
		const auto pix = bpl[i];
		const auto sv = visible_sprites ? sprites[i] : 0;
		if (sv & (0xfe << 16)) {
			first_sprite = std::min(first_sprite, i);
			last_sprite = i;
		}
		// In this event-free span identical raw pairs have identical
		// colours and only set the same sticky collision bits.
		if (pix != previous_bpl || sv != previous_sprite) {
			previous_bpl = pix;
			previous_sprite = sv;
			sample = compose_aga_stable_sample(pix, sv, blank, bitplanes, ham);
			if (bitplanes) {
				bplcollisions |= bplcoltable[pix];
			}
		}
		// HAM consumes every sample, even underneath an opaque sprite.
		if (ham) {
			const auto decoded = decode_pixel_aga(pix);
			if (!sample.sprite) {
				sample.colour = decoded;
			}
		}
		dtbuf[h][i] = sample.colour;
		dtgbuf[h][i] = sample.genlock;
	}
	if (first_sprite < slots) {
		track_autoscale_picture_span(start + first_sprite, start + last_sprite + (1 << hresolution_inv));
	}
	clxdat |= bplcollisions;
	if (!blank) {
		last_bpl_pix = bpl[slots - 1];
	}
}

static void lts_aga_stable_hires(int cnt, int h)
{
	constexpr int slots = 1 << RES_SUPERHIRES;
	const bool blank = denise_blank_active;
	const bool bitplanes = !blank && denise_hdiw && bpl1dat_trigger;
	const bool visible_sprites = !blank && !sprites_hidden;
	const int start = internal_pixel_cnt;
	cnt <<= RES_SUPERHIRES;

	uae_u32 packed_bpl = 0;
	if (bitplanes) {
		std::memcpy(&packed_bpl, loaded_pixs, sizeof packed_bpl);
	}
	const auto pix = static_cast<uae_u8>(packed_bpl);
	const bool uniform_bpl = packed_bpl == pix * 0x01010101u;
	advance_aga_bitplane_burst(cnt);

	int num, raw;
	if (uniform_bpl && denise_sprite_uniform_half_aga(num, raw, cnt, start, visible_sprites)) {
		raw = visible_sprites ? raw : 0;
		uae_u16 collisions = bitplanes ? bplcoltable[pix] : 0;
		uae_u8 sprite = 0;
		if (raw) {
			// A single raw shifter can't set sprite-to-sprite bits. Neither
			// playfield priority nor the render masks feed the collision latch.
			if (currprefs.collision_level > 1 && (sprcolmask & (1u << num))) {
				const unsigned pair = 1u << (1 + (num >> 1));
				const bool aa = (pix & clxcon_bpl_enable_aa) == clxcon_bpl_match_aa;
				if (aa) {
					collisions |= pair << 4;
				}
				if ((aa || bpldualpf) && (pix & clxcon_bpl_enable_55) == clxcon_bpl_match_55) {
					collisions |= pair;
				}
			}
			sprite = denise_single_sprite_colour_aga(pix, num, raw);
		}
		const bool ham = bitplanes && bplmode == CMODE_HAM;
		const auto sample = finish_aga_stable_sample(pix, sprite, blank, bitplanes, ham);
		if (ham) {
			for (int i = 0; i < slots; ++i) {
				const auto decoded = decode_pixel_aga(pix);
				dtbuf[h][i] = sample.sprite ? sample.colour : decoded;
			}
		} else {
			std::fill_n(dtbuf[h], slots, sample.colour);
		}
		std::memset(dtgbuf[h], sample.genlock, slots);

		if (raw && num) {
			track_autoscale_picture_span(start, start + slots - 1 + (1 << hresolution_inv));
		}
		// The guest can clear CLXDAT between halves, even if raw inputs repeat.
		clxdat |= collisions;
		if (!blank) {
			last_bpl_pix = pix;
		}
	} else {
		lts_aga_stable_hires_samples(cnt, h, start, packed_bpl, blank, bitplanes, visible_sprites);
	}

	// STRLONG may read the other row, including its filtered colour data.
	// Keep all four latches even when the host only emits two pixels.
	if (buf1 && denise_pixtotal >= 0) {
		if (!currprefs.gfx_lores_mode && buf1 < denise_pixtotal_max_buf_2x) {
			const int row = h ^ lol;
			const auto colour0 = dtbuf[row][0];
			const auto colour2 = dtbuf[row][2];
			buf1[0] = colour0;
			buf2[0] = colour0;
			if (gbuf) {
				gbuf[0] = dtgbuf[row][0];
			}
			buf1[1] = colour2;
			buf2[1] = colour2;
			buf1 += 2;
			buf2 += 2;
			if (gbuf) {
				gbuf[1] = dtgbuf[row][2];
				gbuf += 2;
			}
		} else {
			const int filter = currprefs.gfx_lores_mode ? 1 : 0;
			for (int i = 0; i < slots && buf1 < denise_pixtotal_max_buf_1x; i += 2) {
				emit_aga_subpixel(h, i + filter, cnt + i + filter, filter ? i : -1);
			}
		}
	}

	internal_pixel_cnt = start + slots;
	finish_aga_subpixel_half();
}

static void lts_aga_collision_hires(int cnt, int cnt_next, int h)
{
	// The horizontal tables cover beam positions. Pending RGA changes are
	// phase-specific: do_aga_unaligned0() commits colour/mode; ...1() commits
	// sprite, bitplane, and fetch-mode changes.
	const bool delayed = h ? bpl1dat_unalign > 0 || spr_unalign_reg[0] || spr_unalign_reg[1]
		|| delayed_fmode != fmode_denise || bplcon4_denise_xor_val != bplcon4_denise_xor_val2
		|| sbasecol[0] != sbasecol2[0] || sbasecol[1] != sbasecol2[1]
		: aga_delayed_color_idx >= 0 || bplmode != bplmode_new;
	if (delayed
#ifdef DEBUGGER
		|| decode_specials_debug
#endif
	) {
		lts_unaligned_aga(cnt, cnt_next, h);
	} else {
		lts_aga_stable_hires(cnt, h);
	}
}

// A return of half0/half1 leaves that half untouched. In particular the
// caller owns half1's next-counter assignment and must not replay this CCK's
// register pipeline. A renderer change during a half is observed only at
// the next CCK boundary, just as in the generated loop.
static NOINLINE int lts_aga_collision_hires_span(void)
{
	while (denise_cck < denise_endcycle) {
		do_denise_cck<true>(denise_linecnt, denise_startpos, denise_cck);
		if (lts_changed) {
			return AGA_COLLISION_SPAN_STOP;
		}
		if (hresolution != RES_HIRES || !aga_subpixel_collisions()) {
			return AGA_COLLISION_SPAN_HALF0;
		}
		render_aga_collision_hires_half(denise_hcounter, denise_hcounter_next, 0);
		if (hresolution != RES_HIRES || !aga_subpixel_collisions()) {
			return AGA_COLLISION_SPAN_HALF1;
		}
		denise_hcounter_next = denise_hcounter_new;
		render_aga_collision_hires_half(denise_hcounter, denise_hcounter_next, 1);

		if (denise_pixtotal == 0) {
			internal_pixel_start_cnt = internal_pixel_cnt;
		}
		denise_hcounter = denise_hcounter_new;
		if (denise_accurate_mode) {
			denise_hcounter_cmp = denise_hcounter_new;
		}
		denise_cck++;
	}
	return AGA_COLLISION_SPAN_STOP;
}
#endif

static void lts_unaligned_ecs(int cnt, int cnt_next, int h)
{
	if (!denise_odd_even) {
		bplshiftcnt[1] = bplshiftcnt[0];
	}

	// hardwired hblank (both aga and ocs/ecs)
	if (cnt_next == denise_hbstrt_lores) {
		do_hbstrt(cnt);
	}
	if (cnt_next == denise_hbstop_lores) {
		do_hbstop(cnt);
	}

	// ocs/ecs hdiw
	if (cnt == denise_hstrt_lores) {
		do_hstrt_ecs(cnt);
	}
	if (cnt == denise_hstop_lores) {
		do_hstop_ecs(cnt);
	}
	if (cnt == 0x40) { // BURST signal activation
		burst_enable();
	}
	if (cnt == 0x52) { // BURST signal deactivation
		burst_disable();
	}
	if (exthblankon_ecsonly) {
		do_exthblankon_ecs();
		if (!denise_csync_blanken2 && denise_csync_blanken && !denise_vblank_active) {
			// When ECS Denise CSYNC programmed blank activates: clear bpl1dat border state and sprite visible state
			hstart_new();
		}
	}

	cnt <<= 2;
	cnt_next <<= 2;

	matchsprites(cnt);

	int dpixcnt = 0;

	int ipix = 0;
	uae_u8 pix0 = 0;
	for (int i = 0; i < (1 << RES_SUPERHIRES); i++, ipix++) {

		if (i == 2) {
			if (h) {
				do_ecs_unaligned1();
			}
			do_ecs_unaligned();
		}

		// bitplanes
		uae_u32 dpix_val = BLANK_COLOR;
		uae_u8 pix = 0;
		uae_u8 gpix = 0xff;
		if (!denise_blank_active) {
			// borderblank ends 1 shres pixel early
			dpix_val = cnt == denise_brdstop && (!denise_hdiw && bpl1dat_trigger && cnt + 1 == denise_hstrt) ? denise_colors.acolors[0] : bordercolor;
			gpix = 0;
			if (denise_hdiw && bpl1dat_trigger) {
				pix = getbpl6();
				if (i == 0) {
					pix0 = pix;
				}

#if 0
				if (reswitch_unalign == 2 && i >= 2) {
					pix = 0;
				}
				if (reswitch_unalign == 3 && i >= 2) {
					pix = 0;
				}
#endif

				// odd to even bitplane collision
				clxdat |= bplcoltable[pix];
				if (decode_specials) {
					pix = decode_denise_specials(pix);
				}
				dpix_val = decode_pixel(pix);
				gpix = pix;
				// borderblank starts 1 shres pixel early
				if (cnt == denise_brdstrt) {
					dpix_val = fullblack;
				}
				last_bpl_pix = pix;
			}
		}

		if (bplcon1_shift[0] == bplcon1_shift[1]) {
			// both even and odd shifting
			bplshiftcnt[0] += denise_res_size;
			if (bplshiftcnt[0] >= 4) {
				bplshiftcnt[0] = 0;
				shiftbpl6();
			}
		} else {
			// even planes shifting
			bplshiftcnt[0] += denise_res_size;
			if (bplshiftcnt[0] >= 4) {
				bplshiftcnt[0] = 0;
				shiftbpl6e();
			}
			// odd planes shifting
			bplshiftcnt[1] += denise_res_size;
			if (bplshiftcnt[1] >= 4) {
				bplshiftcnt[1] = 0;
				shiftbpl6o();
			}
		}

		// sprite rendering
		uae_u32 sv = 0;
		sprite_pixdata = 0;
		if (denise_spr_nr_armeds) {
			uae_u32 svt = denise_render_sprites();
			if (!denise_blank_active) {
				sprite_pixdata = svt;
				if (!sprites_hidden) {
					sv = sprite_pixdata;
				}
			}
		}

		if (sv) {
			uae_u32 spix = denise_render_sprites_ecs(pix, pix0, sv);
			if (spix) {
				dpix_val = denise_colors.acolors[spix];
				gpix = spix;
			}
		}

		dtbuf[h][ipix] = dpix_val;
		dtgbuf[h][ipix] = gpix;

		// bitplane and sprite merge & output
		if (buf1 && denise_pixtotal >= 0 && buf1 < denise_pixtotal_max_buf_1x) {

			if (currprefs.gfx_lores_mode && hresolution_inv == 2) {
				if (ipix == 1 || ipix == 3) {
					uae_u32 t0 = dtbuf[h ^ lol][ipix];
					uae_u32 t1 = dtbuf[h ^ lol][ipix - 1];
					uae_u32 t = filter_pixel(t0, t1);
#ifdef DEBUGGER
					if (decode_specials_debug) {
						t = decode_denise_specials_debug(t, cnt);
					}
#endif
					*buf1++ = t;
					*buf2++ = t;
					if (gbuf) {
						*gbuf++ = dtgbuf[h ^ lol][ipix];
					}
				}
			} else {
				if (!dpixcnt) {
					uae_u32 t = dtbuf[h ^ lol][ipix];
#ifdef DEBUGGER
					if (decode_specials_debug) {
						t = decode_denise_specials_debug(t, cnt);
					}
#endif
					*buf1++ = t;
					*buf2++ = t;
					if (gbuf) {
						*gbuf++ = dtgbuf[h ^ lol][ipix];
					}
				}
			}
		}

		dpixcnt += hresolution_add;
		dpixcnt &= (1 << RES_SUPERHIRES) - 1;

		cnt++;
		cnt_next++;
		internal_pixel_cnt++;
	}

	int dhv = denise_hcounter_cmp & bplcon1_shift_mask;
	if (bplcon1_shift[0] == bplcon1_shift[1]) {
		// both even and odd planes copy
		if (bpldat_copy[0] && dhv == bplcon1_shift[0]) {
			copybpl6();
		}
	} else {
		// even planes copy
		if (bpldat_copy[0] && dhv == bplcon1_shift[0]) {
			copybpl6e();
		}
		// odd planes copy
		if (bpldat_copy[1] && dhv == bplcon1_shift[1]) {
			copybpl6o();
		}
	}

	sprites_hidden = sprites_hidden2;

#ifdef DEBUGGER
	*debug_dma_dhpos_odd = denise_hcounter;
#endif

	denise_pixtotal++;
	denise_hcounter_cmp++;
	denise_hcounter++;
	denise_hcounter &= 511;
	denise_hcounter_next++;
	denise_hcounter_next &= 511;

	if (!denise_odd_even) {
		bplshiftcnt[1] = bplshiftcnt[0];
	}
}

/* We use the compiler's inlining ability to ensure that PLANES is in effect a compile time
constant.  That will cause some unnecessary code to be optimized away.
Don't touch this if you don't know what you are doing.  */

#define MERGE32(a,b,mask,shift) do {\
	uae_u32 tmp = mask & (a ^ (b >> shift)); \
	a ^= tmp; \
	b ^= (tmp << shift); \
} while (0)

#define MERGE64(a,b,mask,shift) do {\
	uae_u64 tmp = mask & (a ^ (b >> shift)); \
	a ^= tmp; \
	b ^= (tmp << shift); \
} while (0)

#define DOLINE_SWAP 0

STATIC_INLINE uae_u32 GETLONG32_16(uae_u8 *P)
{
	uae_u32 v = (*(uae_u32 *)P);
	v = (v >> 16) | (v << 16);
	return v;
}
#define GETLONG32_8(P) (do_get_mem_long((uae_u32*)P))
#define GETLONG32_32(P) (*((uae_u32*)P))
#define GETLONG32_64(P) (*((uae_u32*)P))
#define GETLONG64(P) (*(uae_u64*)P)


STATIC_INLINE void pfield_doline32_8(uae_u32 *pixels, int wordcount, int planes, uae_u8 *real_bplpt[8])
{
	while (wordcount-- > 0) {
		uae_u32 b0, b1, b2, b3, b4, b5, b6, b7;

		b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0, b7 = 0;
		switch (planes) {
#ifdef AGA
			case 8: b0 = GETLONG32_8(real_bplpt[7]); real_bplpt[7] += 4;
			case 7: b1 = GETLONG32_8(real_bplpt[6]); real_bplpt[6] += 4;
#endif
			case 6: b2 = GETLONG32_8(real_bplpt[5]); real_bplpt[5] += 4;
			case 5: b3 = GETLONG32_8(real_bplpt[4]); real_bplpt[4] += 4;
			case 4: b4 = GETLONG32_8(real_bplpt[3]); real_bplpt[3] += 4;
			case 3: b5 = GETLONG32_8(real_bplpt[2]); real_bplpt[2] += 4;
			case 2: b6 = GETLONG32_8(real_bplpt[1]); real_bplpt[1] += 4;
			case 1: b7 = GETLONG32_8(real_bplpt[0]); real_bplpt[0] += 4;
		}

		MERGE32(b0, b1, 0x55555555, 1);
		MERGE32(b2, b3, 0x55555555, 1);
		MERGE32(b4, b5, 0x55555555, 1);
		MERGE32(b6, b7, 0x55555555, 1);

		MERGE32(b0, b2, 0x33333333, 2);
		MERGE32(b1, b3, 0x33333333, 2);
		MERGE32(b4, b6, 0x33333333, 2);
		MERGE32(b5, b7, 0x33333333, 2);

		MERGE32(b0, b4, 0x0f0f0f0f, 4);
		MERGE32(b1, b5, 0x0f0f0f0f, 4);
		MERGE32(b2, b6, 0x0f0f0f0f, 4);
		MERGE32(b3, b7, 0x0f0f0f0f, 4);

		MERGE32(b0, b1, 0x00ff00ff, 8);
		MERGE32(b2, b3, 0x00ff00ff, 8);
		MERGE32(b4, b5, 0x00ff00ff, 8);
		MERGE32(b6, b7, 0x00ff00ff, 8);

		MERGE32(b0, b2, 0x0000ffff, 16);
#if DOLINE_SWAP
		pixels[0] = b0;
		pixels[4] = b2;
#else
		do_put_mem_long(pixels + 0, b0);
		do_put_mem_long(pixels + 4, b2);
#endif
		MERGE32(b1, b3, 0x0000ffff, 16);
#if DOLINE_SWAP
		pixels[2] = b1;
		pixels[6] = b3;
#else
		do_put_mem_long(pixels + 2, b1);
		do_put_mem_long(pixels + 6, b3);
#endif
		MERGE32(b4, b6, 0x0000ffff, 16);
#if DOLINE_SWAP
		pixels[1] = b4;
		pixels[5] = b6;
#else
		do_put_mem_long(pixels + 1, b4);
		do_put_mem_long(pixels + 5, b6);
#endif
		MERGE32(b5, b7, 0x0000ffff, 16);
#if DOLINE_SWAP
		pixels[3] = b5;
		pixels[7] = b7;
#else
		do_put_mem_long(pixels + 3, b5);
		do_put_mem_long(pixels + 7, b7);
#endif
		pixels += 8;
	}
}

/* ---- SIMD bitplane merge: ARM64 NEON ---- */

#ifdef HAVE_NEON

#define MERGE32_NEON(a, b, mask_vec, shift) do { \
	uint32x4_t tmp = vandq_u32(mask_vec, veorq_u32(a, vshrq_n_u32(b, shift))); \
	a = veorq_u32(a, tmp); \
	b = veorq_u32(b, vshlq_n_u32(tmp, shift)); \
} while (0)

static inline uint32x4_t neon_bswap32(uint32x4_t v)
{
	return vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(v)));
}

static void pfield_doline32_8_neon(uae_u32 *pixels, int wordcount, int planes, uae_u8 *real_bplpt[8])
{
	const uint32x4_t mask55 = vdupq_n_u32(0x55555555);
	const uint32x4_t mask33 = vdupq_n_u32(0x33333333);
	const uint32x4_t mask0f = vdupq_n_u32(0x0f0f0f0f);
	const uint32x4_t maskff = vdupq_n_u32(0x00ff00ff);
	const uint32x4_t maskffff = vdupq_n_u32(0x0000ffff);

	int simd_count = wordcount >> 2;
	int tail = wordcount & 3;

	while (simd_count-- > 0) {
		uint32x4_t b0, b1, b2, b3, b4, b5, b6, b7;

		b0 = vdupq_n_u32(0); b1 = b0; b2 = b0; b3 = b0;
		b4 = b0; b5 = b0; b6 = b0; b7 = b0;

		switch (planes) {
#ifdef AGA
			case 8: b0 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[7])); real_bplpt[7] += 16;
			case 7: b1 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[6])); real_bplpt[6] += 16;
#endif
			case 6: b2 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[5])); real_bplpt[5] += 16;
			case 5: b3 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[4])); real_bplpt[4] += 16;
			case 4: b4 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[3])); real_bplpt[3] += 16;
			case 3: b5 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[2])); real_bplpt[2] += 16;
			case 2: b6 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[1])); real_bplpt[1] += 16;
			case 1: b7 = neon_bswap32(vld1q_u32((const uint32_t *)real_bplpt[0])); real_bplpt[0] += 16;
		}

		MERGE32_NEON(b0, b1, mask55, 1);
		MERGE32_NEON(b2, b3, mask55, 1);
		MERGE32_NEON(b4, b5, mask55, 1);
		MERGE32_NEON(b6, b7, mask55, 1);

		MERGE32_NEON(b0, b2, mask33, 2);
		MERGE32_NEON(b1, b3, mask33, 2);
		MERGE32_NEON(b4, b6, mask33, 2);
		MERGE32_NEON(b5, b7, mask33, 2);

		MERGE32_NEON(b0, b4, mask0f, 4);
		MERGE32_NEON(b1, b5, mask0f, 4);
		MERGE32_NEON(b2, b6, mask0f, 4);
		MERGE32_NEON(b3, b7, mask0f, 4);

		MERGE32_NEON(b0, b1, maskff, 8);
		MERGE32_NEON(b2, b3, maskff, 8);
		MERGE32_NEON(b4, b5, maskff, 8);
		MERGE32_NEON(b6, b7, maskff, 8);

		MERGE32_NEON(b0, b2, maskffff, 16);
		MERGE32_NEON(b1, b3, maskffff, 16);
		MERGE32_NEON(b4, b6, maskffff, 16);
		MERGE32_NEON(b5, b7, maskffff, 16);

		b0 = neon_bswap32(b0); b1 = neon_bswap32(b1);
		b2 = neon_bswap32(b2); b3 = neon_bswap32(b3);
		b4 = neon_bswap32(b4); b5 = neon_bswap32(b5);
		b6 = neon_bswap32(b6); b7 = neon_bswap32(b7);

		/* Transpose 8×4 output matrix using zip to avoid SIMD→scalar stalls.
		 * Output order per word: [b0, b4, b1, b5, b2, b6, b3, b7] */
		uint32x4_t z04_lo = vzip1q_u32(b0, b4); uint32x4_t z04_hi = vzip2q_u32(b0, b4);
		uint32x4_t z15_lo = vzip1q_u32(b1, b5); uint32x4_t z15_hi = vzip2q_u32(b1, b5);
		uint32x4_t z26_lo = vzip1q_u32(b2, b6); uint32x4_t z26_hi = vzip2q_u32(b2, b6);
		uint32x4_t z37_lo = vzip1q_u32(b3, b7); uint32x4_t z37_hi = vzip2q_u32(b3, b7);

		vst1q_u32(pixels +  0, vcombine_u32(vget_low_u32(z04_lo), vget_low_u32(z15_lo)));
		vst1q_u32(pixels +  4, vcombine_u32(vget_low_u32(z26_lo), vget_low_u32(z37_lo)));
		vst1q_u32(pixels +  8, vcombine_u32(vget_high_u32(z04_lo), vget_high_u32(z15_lo)));
		vst1q_u32(pixels + 12, vcombine_u32(vget_high_u32(z26_lo), vget_high_u32(z37_lo)));
		vst1q_u32(pixels + 16, vcombine_u32(vget_low_u32(z04_hi), vget_low_u32(z15_hi)));
		vst1q_u32(pixels + 20, vcombine_u32(vget_low_u32(z26_hi), vget_low_u32(z37_hi)));
		vst1q_u32(pixels + 24, vcombine_u32(vget_high_u32(z04_hi), vget_high_u32(z15_hi)));
		vst1q_u32(pixels + 28, vcombine_u32(vget_high_u32(z26_hi), vget_high_u32(z37_hi)));

		pixels += 32;
	}

	if (tail > 0) {
		pfield_doline32_8(pixels, tail, planes, real_bplpt);
	}
}

#endif /* HAVE_NEON */

/* ---- SIMD bitplane merge: x86_64 SSE2 ---- */

#ifdef HAVE_SSE2

#define MERGE32_SSE2(a, b, mask_vec, shift) do { \
	__m128i tmp = _mm_and_si128(mask_vec, _mm_xor_si128(a, _mm_srli_epi32(b, shift))); \
	a = _mm_xor_si128(a, tmp); \
	b = _mm_xor_si128(b, _mm_slli_epi32(tmp, shift)); \
} while (0)

static inline __m128i sse2_load_bswap32(const uae_u8 *ptr)
{
	__m128i v = _mm_loadu_si128((const __m128i *)ptr);
#ifdef __SSSE3__
	__m128i byte_mask = _mm_set_epi8(12,13,14,15, 8,9,10,11, 4,5,6,7, 0,1,2,3);
	return _mm_shuffle_epi8(v, byte_mask);
#else
	__m128i hi = _mm_srli_epi16(v, 8);
	__m128i lo = _mm_slli_epi16(v, 8);
	v = _mm_or_si128(hi, lo);
	v = _mm_shufflelo_epi16(v, _MM_SHUFFLE(2,3,0,1));
	v = _mm_shufflehi_epi16(v, _MM_SHUFFLE(2,3,0,1));
	return v;
#endif
}

static inline void sse2_store_bswap32(uae_u32 *dst, __m128i v)
{
#ifdef __SSSE3__
	__m128i byte_mask = _mm_set_epi8(12,13,14,15, 8,9,10,11, 4,5,6,7, 0,1,2,3);
	_mm_storeu_si128((__m128i *)dst, _mm_shuffle_epi8(v, byte_mask));
#else
	__m128i hi = _mm_srli_epi16(v, 8);
	__m128i lo = _mm_slli_epi16(v, 8);
	v = _mm_or_si128(hi, lo);
	v = _mm_shufflelo_epi16(v, _MM_SHUFFLE(2,3,0,1));
	v = _mm_shufflehi_epi16(v, _MM_SHUFFLE(2,3,0,1));
	_mm_storeu_si128((__m128i *)dst, v);
#endif
}

static void pfield_doline32_8_sse2(uae_u32 *pixels, int wordcount, int planes, uae_u8 *real_bplpt[8])
{
	const __m128i mask55 = _mm_set1_epi32(0x55555555);
	const __m128i mask33 = _mm_set1_epi32(0x33333333);
	const __m128i mask0f = _mm_set1_epi32(0x0f0f0f0f);
	const __m128i maskff = _mm_set1_epi32(0x00ff00ff);
	const __m128i maskffff = _mm_set1_epi32(0x0000ffff);

	int simd_count = wordcount >> 2;
	int tail = wordcount & 3;

	while (simd_count-- > 0) {
		__m128i b0, b1, b2, b3, b4, b5, b6, b7;

		b0 = _mm_setzero_si128(); b1 = b0; b2 = b0; b3 = b0;
		b4 = b0; b5 = b0; b6 = b0; b7 = b0;

		switch (planes) {
#ifdef AGA
			case 8: b0 = sse2_load_bswap32(real_bplpt[7]); real_bplpt[7] += 16;
			case 7: b1 = sse2_load_bswap32(real_bplpt[6]); real_bplpt[6] += 16;
#endif
			case 6: b2 = sse2_load_bswap32(real_bplpt[5]); real_bplpt[5] += 16;
			case 5: b3 = sse2_load_bswap32(real_bplpt[4]); real_bplpt[4] += 16;
			case 4: b4 = sse2_load_bswap32(real_bplpt[3]); real_bplpt[3] += 16;
			case 3: b5 = sse2_load_bswap32(real_bplpt[2]); real_bplpt[2] += 16;
			case 2: b6 = sse2_load_bswap32(real_bplpt[1]); real_bplpt[1] += 16;
			case 1: b7 = sse2_load_bswap32(real_bplpt[0]); real_bplpt[0] += 16;
		}

		MERGE32_SSE2(b0, b1, mask55, 1);
		MERGE32_SSE2(b2, b3, mask55, 1);
		MERGE32_SSE2(b4, b5, mask55, 1);
		MERGE32_SSE2(b6, b7, mask55, 1);

		MERGE32_SSE2(b0, b2, mask33, 2);
		MERGE32_SSE2(b1, b3, mask33, 2);
		MERGE32_SSE2(b4, b6, mask33, 2);
		MERGE32_SSE2(b5, b7, mask33, 2);

		MERGE32_SSE2(b0, b4, mask0f, 4);
		MERGE32_SSE2(b1, b5, mask0f, 4);
		MERGE32_SSE2(b2, b6, mask0f, 4);
		MERGE32_SSE2(b3, b7, mask0f, 4);

		MERGE32_SSE2(b0, b1, maskff, 8);
		MERGE32_SSE2(b2, b3, maskff, 8);
		MERGE32_SSE2(b4, b5, maskff, 8);
		MERGE32_SSE2(b6, b7, maskff, 8);

		MERGE32_SSE2(b0, b2, maskffff, 16);
		MERGE32_SSE2(b1, b3, maskffff, 16);
		MERGE32_SSE2(b4, b6, maskffff, 16);
		MERGE32_SSE2(b5, b7, maskffff, 16);

		/* Transpose 8×4 output matrix using unpack to avoid scalar scatter.
		 * Output order per word: [b0, b4, b1, b5, b2, b6, b3, b7] */
		__m128i z04_lo = _mm_unpacklo_epi32(b0, b4); __m128i z04_hi = _mm_unpackhi_epi32(b0, b4);
		__m128i z15_lo = _mm_unpacklo_epi32(b1, b5); __m128i z15_hi = _mm_unpackhi_epi32(b1, b5);
		__m128i z26_lo = _mm_unpacklo_epi32(b2, b6); __m128i z26_hi = _mm_unpackhi_epi32(b2, b6);
		__m128i z37_lo = _mm_unpacklo_epi32(b3, b7); __m128i z37_hi = _mm_unpackhi_epi32(b3, b7);

		sse2_store_bswap32(pixels +  0, _mm_unpacklo_epi64(z04_lo, z15_lo));
		sse2_store_bswap32(pixels +  4, _mm_unpacklo_epi64(z26_lo, z37_lo));
		sse2_store_bswap32(pixels +  8, _mm_unpackhi_epi64(z04_lo, z15_lo));
		sse2_store_bswap32(pixels + 12, _mm_unpackhi_epi64(z26_lo, z37_lo));
		sse2_store_bswap32(pixels + 16, _mm_unpacklo_epi64(z04_hi, z15_hi));
		sse2_store_bswap32(pixels + 20, _mm_unpacklo_epi64(z26_hi, z37_hi));
		sse2_store_bswap32(pixels + 24, _mm_unpackhi_epi64(z04_hi, z15_hi));
		sse2_store_bswap32(pixels + 28, _mm_unpackhi_epi64(z26_hi, z37_hi));

		pixels += 32;
	}

	if (tail > 0) {
		pfield_doline32_8(pixels, tail, planes, real_bplpt);
	}
}

#endif /* HAVE_SSE2 */

/* ---- NOINLINE dispatch wrappers ---- */

/* See above for comments on inlining.  These functions should _not_
be inlined themselves.  */
static void NOINLINE pfield_doline32_n1_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 1, real_bplpt); }
static void NOINLINE pfield_doline32_n2_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 2, real_bplpt); }
static void NOINLINE pfield_doline32_n3_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 3, real_bplpt); }
static void NOINLINE pfield_doline32_n4_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 4, real_bplpt); }
static void NOINLINE pfield_doline32_n5_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 5, real_bplpt); }
static void NOINLINE pfield_doline32_n6_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 6, real_bplpt); }
#ifdef AGA
static void NOINLINE pfield_doline32_n7_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 7, real_bplpt); }
static void NOINLINE pfield_doline32_n8_8(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8(data, count, 8, real_bplpt); }
#endif

/* SIMD NOINLINE wrappers */
#ifdef HAVE_NEON
static void NOINLINE pfield_doline32_n1_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 1, real_bplpt); }
static void NOINLINE pfield_doline32_n2_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 2, real_bplpt); }
static void NOINLINE pfield_doline32_n3_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 3, real_bplpt); }
static void NOINLINE pfield_doline32_n4_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 4, real_bplpt); }
static void NOINLINE pfield_doline32_n5_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 5, real_bplpt); }
static void NOINLINE pfield_doline32_n6_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 6, real_bplpt); }
#ifdef AGA
static void NOINLINE pfield_doline32_n7_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 7, real_bplpt); }
static void NOINLINE pfield_doline32_n8_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_neon(data, count, 8, real_bplpt); }
#endif
#elif defined(HAVE_SSE2)
static void NOINLINE pfield_doline32_n1_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 1, real_bplpt); }
static void NOINLINE pfield_doline32_n2_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 2, real_bplpt); }
static void NOINLINE pfield_doline32_n3_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 3, real_bplpt); }
static void NOINLINE pfield_doline32_n4_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 4, real_bplpt); }
static void NOINLINE pfield_doline32_n5_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 5, real_bplpt); }
static void NOINLINE pfield_doline32_n6_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 6, real_bplpt); }
#ifdef AGA
static void NOINLINE pfield_doline32_n7_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 7, real_bplpt); }
static void NOINLINE pfield_doline32_n8_8_simd(uae_u32 *data, int count, uae_u8 *real_bplpt[8]) { pfield_doline32_8_sse2(data, count, 8, real_bplpt); }
#endif
#endif /* HAVE_SSE2 */

static void pfield_doline_8(int planecnt, int wordcount, uae_u8 *datap, struct linestate *ls)
{
	uae_u8 **real_bplpt = ls->bplpt;
	uae_u32 *data = (uae_u32 *)datap;

#if defined(HAVE_NEON) || defined(HAVE_SSE2)
	if (wordcount >= 4) {
		switch (planecnt) {
			default: break;
			case 0: memset(data, 0, wordcount * 32); return;
			case 1: pfield_doline32_n1_8_simd(data, wordcount, real_bplpt); return;
			case 2: pfield_doline32_n2_8_simd(data, wordcount, real_bplpt); return;
			case 3: pfield_doline32_n3_8_simd(data, wordcount, real_bplpt); return;
			case 4: pfield_doline32_n4_8_simd(data, wordcount, real_bplpt); return;
			case 5: pfield_doline32_n5_8_simd(data, wordcount, real_bplpt); return;
			case 6: pfield_doline32_n6_8_simd(data, wordcount, real_bplpt); return;
#ifdef AGA
			case 7: pfield_doline32_n7_8_simd(data, wordcount, real_bplpt); return;
			case 8: pfield_doline32_n8_8_simd(data, wordcount, real_bplpt); return;
#endif
		}
	}
#endif

	switch (planecnt) {
		default: break;
		case 0: memset(data, 0, wordcount * 32); break;
		case 1: pfield_doline32_n1_8(data, wordcount, real_bplpt); break;
		case 2: pfield_doline32_n2_8(data, wordcount, real_bplpt); break;
		case 3: pfield_doline32_n3_8(data, wordcount, real_bplpt); break;
		case 4: pfield_doline32_n4_8(data, wordcount, real_bplpt); break;
		case 5: pfield_doline32_n5_8(data, wordcount, real_bplpt); break;
		case 6: pfield_doline32_n6_8(data, wordcount, real_bplpt); break;
#ifdef AGA
		case 7: pfield_doline32_n7_8(data, wordcount, real_bplpt); break;
		case 8: pfield_doline32_n8_8(data, wordcount, real_bplpt); break;
#endif
	}
}



static int r_shift(int v, int shift)
{
	if (shift >= 0) {
		return v >> shift;
	} else {
		return v << (-shift);
	}
}
static int l_shift(int v, int shift)
{
	if (shift >= 0) {
		return v << shift;
	} else {
		return v >> (-shift);
	}
}

static void draw_blank_start(int len)
{
	if (len > 0 && buf1 < (uae_u32*)xlinebuffer_start) {
		int d = addrdiff((uae_u32*)xlinebuffer_start, buf1);
		buf1 += d;
		if (buf2) {
			buf2 += d;
		}
		if (gbuf) {
			gbuf += d;
		}
		len -= d;
	}
	if (len > 0) {
		if (buf1 + len > (uae_u32*)xlinebuffer_end) {
			len = addrdiff((uae_u32*)xlinebuffer_end, buf1);
		}
		if (len > 0) {
			memset(buf1, 0, len * sizeof(uae_u32));
			if (buf2) {
				memset(buf2, 0, len * sizeof(uae_u32));
			}
			if (gbuf) {
				memset(gbuf, 0xff, len);
			}
		}
	}
}
static void draw_blank_end(void)
{
	if (buf1 < (uae_u32*)xlinebuffer_start) {
		buf1 = (uae_u32*)xlinebuffer_start;
		buf2 = (uae_u32*)xlinebuffer2_start;
		gbuf = xlinebuffer_genlock_start;
	}
	if (buf1 < (uae_u32*)xlinebuffer_end) {
		int len = addrdiff((uae_u32*)xlinebuffer_end, buf1);
		if (len > 0) {
			memset(buf1, 0, len * sizeof(uae_u32));
			buf1 += len;
			if (buf2) {
				memset(buf2, 0, len * sizeof(uae_u32));
				buf2 += len;
			}
			if (gbuf) {
				memset(gbuf, 0xff, len);
				gbuf += len;
			}
		}
	}
}

static void fill_border(struct linestate *ls, int total, uae_u32 bgcol)
{
	if (total <= 0) {
		return;
	}
	if (addrdiff((uae_u32*)xlinebuffer_end, buf1) < total) {
		total = addrdiff((uae_u32*)xlinebuffer_end, buf1);
	}
	if (gbuf && total > 0) {
		uae_u8 b = get_genlock_transparency_border_fast(ls->bplcon3);
		memset(gbuf, b, total);
		gbuf += total;
	}
	if (buf2) {
		while (total >= 8) {
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;

			*buf2++ = bgcol;
			*buf2++ = bgcol;
			*buf2++ = bgcol;
			*buf2++ = bgcol;
			*buf2++ = bgcol;
			*buf2++ = bgcol;
			*buf2++ = bgcol;
			*buf2++ = bgcol;

			total -= 8;
		}
		while (total > 0) {
			*buf1++ = bgcol;
			*buf2++ = bgcol;
			total--;
		}
	} else {
		while (total >= 8) {
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			*buf1++ = bgcol;
			total -= 8;
		}
		while (total > 0) {
			*buf1++ = bgcol;
			total--;
		}
	}
}

// draw border from hb to hb
void draw_denise_border_line_fast(int gfx_ypos, bool blank, enum nln_how how, struct linestate *ls)
{
#ifdef AMIBERRY
	dmabuf_surface_reclaim();
#endif
	if (ls->strlong_seen) {
		set_strlong();
	}

	get_line(0, gfx_ypos, how, ls->lol_shift_prev);

	if (!buf1 && !ls->blankedline && denise_planes > 0 && !blank) {
		resolution_count[denise_res]++;
	}
	lines_count++;

	if (!buf1) {
		return;
	}

	if (ls->blankedline) {
		blankline();
		return;
	}
	bool hiddenblank = this_line->linear_vpos >= denise_vblank_extra_bottom[1] || this_line->linear_vpos < denise_vblank_extra_top[1];
	if (hiddenblank && markblankline(gfx_ypos, how)) {
		return;
	}

	uae_u32 *buf1p = buf1;
	uae_u32 *buf2p = buf2 != buf1 ? buf2 : NULL;
	uae_u8 *gbufp = gbuf;

	buf1t = buf1;
	buf2t = buf2;
	bufdt = buf_d;
	bufg = gbuf;

	int rshift = hresolution_inv;

	bool ecsena = ecs_denise && (ls->bplcon0 & 1) != 0;
	bool brdblank = (ls->bplcon3 & 0x20) && ecsena;

	uae_u32 bgcol = brdblank ? 0x000000 : getxcolor(ls->color0);

	int hbstrt_offset = ls->hbstrt_offset >> rshift;
	int hbstop_offset = ls->hbstop_offset >> rshift;



	int draw_end = ls->internal_pixel_cnt >> rshift;
	int draw_startoffset = ls->internal_pixel_start_cnt >> rshift;

	//write_log("%d %08x %03d %03d %03d %03d\n", vpos, ls->color0, hbstrt_offset, hbstop_offset, draw_startoffset, draw_end);

	buf1 = buf1p;
	buf2 = buf2p;
	gbuf = gbufp;

	if (blank)  {
		int len = addrdiff((uae_u32*)xlinebuffer_end, buf1);
		if (len > 0) {
			memset(buf1, 0, len * sizeof(uae_u32));
			if (buf2) {
				memset(buf2, 0, len * sizeof(uae_u32));
			}
			if (gbuf) {
				memset(gbuf, 0xff, len);
			}
		}
	} else {
		if (full_line_draw) {
			draw_blank_start(hbstop_offset);
		}
		int start = draw_startoffset;
		if (start < hbstop_offset) {
			int diff = hbstop_offset - start;
			buf1 += diff;
			if (buf2) {
				buf2 += diff;
			}
			if (gbuf) {
				gbuf += diff;
			}
			start = hbstop_offset;
		}
		int end = draw_end > hbstrt_offset ? hbstrt_offset : draw_end;
		int total = end - start;

		fill_border(ls, total, bgcol);
		if (full_line_draw) {
			draw_blank_end();
		}

		edgeblanking(gfx_ypos, ls->hbstrt_offset, ls->hbstop_offset, ls->internal_pixel_start_cnt, ls->strlong_seen, ls->lol, ls->lol_shift_prev);

		if (need_genlock_data && gbuf && total > 0) {
			int max = addrdiff(xlinebuffer_genlock_end, gbuf);
			if (max > 0) {
				total += GENLOCK_EXTRA_CLEAR;
				if (total > max) {
					total = max;
				}
				memset(gbuf, 0xff, total);
			}
		}
	}
}

static int ltsf_init(int draw_start, int draw_startoffset, int *draw_end, int hbstrt_offset, int hbstop_offset, int bpl1dat_trigger_offset, uae_u8 *buf_end, uae_u32 *buf1)
{
	int end = *draw_end;
	if (end > hbstrt_offset) {
		end = hbstrt_offset;
	}
	int cnt = *draw_end;
	if (cnt > draw_startoffset) {
		cnt = draw_startoffset;
	}
	if (cnt > hbstop_offset && hbstop_offset >= draw_start) {
		cnt = hbstop_offset;
	}
	if (cnt > bpl1dat_trigger_offset && bpl1dat_trigger_offset >= draw_start) {
		cnt = bpl1dat_trigger_offset;
	}
	int max = addrdiff(buf_end, (uae_u8*)buf1) / sizeof(uae_u32);
	int w = end - cnt;
	if (w > max) {
		end -= w - max;
	}
	*draw_end = end;
	return cnt;
}

void draw_denise_bitplane_line_fast(int gfx_ypos, enum nln_how how, struct linestate *ls)
{
#ifdef AMIBERRY
	dmabuf_surface_reclaim();
#endif
	if (ls->strlong_seen) {
		set_strlong();
	}

	get_line(0, gfx_ypos, how, ls->lol_shift_prev);
	
	//write_log("* %d %d\n", gfx_ypos, vpos);

	if (!buf1 && !ls->blankedline && denise_planes > 0) {
		resolution_count[denise_res]++;
	}
	lines_count++;

	if (!buf1) {
		return;
	}

	if (ls->blankedline) {
		blankline();
		return;
	}
	bool hiddenblank = this_line->linear_vpos >= denise_vblank_extra_bottom[1] || this_line->linear_vpos < denise_vblank_extra_top[1];
	if (hiddenblank && markblankline(gfx_ypos, how)) {
		return;
	}

	uae_u32 *buf1p = buf1;
	uae_u32 *buf2p = buf2 != buf1 ? buf2 : NULL;
	uae_u8 *gbufp = gbuf;

	buf1t = buf1;
	buf2t = buf2;
	bufdt = buf_d;
	bufg = gbuf;

	int planecnt = GET_PLANES(ls->bplcon0);
	int res = GET_RES_DENISE(ls->bplcon0);
	bool dpf = (ls->bplcon0 & 0x400) != 0;
	if (denise_ecsshres) {
		dpf = false; // ECS Denise superhires: dpf is not supported.
	}
	bool ham = (ls->bplcon0 & 0x800) != 0;
	int fmode = 16 << (((ls->fmode & 3) == 3 ? 2 : (ls->fmode & 3)));

	bool ehb = planecnt == 6 && !ham && !dpf && (!ecs_denise || !(ls->bplcon2 & 0x200));
	int mode = CMODE_NORMAL;
	if (ham) {
		mode = CMODE_HAM;
		last_bpl_pix = 0;
		setlasthamcolor();
	} else if (dpf) {
		mode = CMODE_DUALPF;
	} else if (ehb) {
		mode = CMODE_EXTRAHB;
	}
	int ltsidx = mode + 5 * res + 5 * 3 * hresolution;
	if (buf2p) {
		ltsidx += 5 * 3 * 3;
	}

	LINETOSRC_FUNCF ltsf;
	if (aga_mode) {
		if (need_genlock_data) {
			ltsf = linetoscr_aga_genlock_fast_funcs[ltsidx];
			if (currprefs.gfx_lores_mode && linetoscr_aga_genlock_fast_funcs_filtered[ltsidx]) {
				ltsf = linetoscr_aga_genlock_fast_funcs_filtered[ltsidx];
			}
		} else {
			ltsf = linetoscr_aga_fast_funcs[ltsidx];
			if (currprefs.gfx_lores_mode && linetoscr_aga_fast_funcs_filtered[ltsidx]) {
				ltsf = linetoscr_aga_fast_funcs_filtered[ltsidx];
			}
		}
	} else {
		if (need_genlock_data) {
			ltsf = linetoscr_ecs_genlock_fast_funcs[ltsidx];
			if (currprefs.gfx_lores_mode && linetoscr_ecs_genlock_fast_funcs_filtered[ltsidx]) {
				ltsf = linetoscr_ecs_genlock_fast_funcs_filtered[ltsidx];
			}
		} else {
			ltsf = linetoscr_ecs_fast_funcs[ltsidx];
			if (currprefs.gfx_lores_mode && linetoscr_ecs_fast_funcs_filtered[ltsidx]) {
				ltsf = linetoscr_ecs_fast_funcs_filtered[ltsidx];
			}
		}
	}

	uae_u32 *cstart = chunky_out + 1024;
	int len = (ls->bpllen + 3) / 4;
	int byteoutlen = len * 8 * 4;
	pfield_doline_8(planecnt, len, (uae_u8*)cstart, ls);
	// if previous line was longer: clear the unused part
	if (chunky_out_prev_len > byteoutlen) {
		memset((uae_u8*)cstart + byteoutlen, 0, chunky_out_prev_len - byteoutlen);
	}
	chunky_out_prev_len = byteoutlen;

	bool ecsena = ecs_denise && (ls->bplcon0 & 1) != 0;
	bool brdblank = (ls->bplcon3 & 0x20) && ecsena;

	uae_u32 bgcol;
	if (aga_mode) {
		bgcol = brdblank ? 0x000000 : getxcolor(ls->color0);
	} else if (res == 2) {
		bgcol = brdblank ? 0x000000 : bordercolor_ecs_shres;
	} else {
		bgcol = brdblank ? 0x000000 : getxcolor(ls->color0);
	}
	
	//bgcol = 0xff00;

	uae_u8 *cp = (uae_u8*)cstart;
	uae_u8 *cp2 = cp;

	if (!aga_mode) {
		// OCS/ECS PF2 >= 5 and bit in plane 5 set: other planes are ignored in color selection.
		int plf1pri = (ls->bplcon2 >> 0) & 7;
		int plf2pri = (ls->bplcon2 >> 3) & 7;
		if (!ham && !dpf && planecnt >= 5 && plf2pri >= 5) {
			for (int i = 0; i < len * 4 * 8; i++) {
				if (cp[i] & 0x10) {
					cp[i] = 0x10;
				}
			}
		}
		// OCS/ECS DPF feature: if matching plf2pri>=5: value is always 0
		if (dpf && (plf1pri >= 5 || plf2pri >= 5)) {
			for (int i = 0; i < len * 4 * 8; i++) {
				uae_u8 pix = cp[i];
				uae_u8 mask1 = 0x01 | 0x04 | 0x10;
				uae_u8 mask2 = 0x02 | 0x08 | 0x20;
				if (plf1pri >= 5 && (pix & mask1)) {
					pix |= 0x40;
				}
				if (plf2pri >= 5 && (pix & mask2)) {
					pix |= 0x80;
				}
				cp[i] = pix;
			}
		}
	}

	int doubling = hresolution - res;
	int rshift = hresolution_inv;
	if (denise_ecsshres) {
		// ECS SHRES logic generates 4 shres pixels simultaneously.
		doubling += 2;
	}

	int delay1 = (ls->bplcon1 & 0x0f) | ((ls->bplcon1 & 0x0c00) >> 6);
	int delaymask = (fmode >> res) - 1;
	int delayoffset = ls->fetchmode_size - (((ls->ddfstrt - 0x18) & ls->fetchstart_mask) << 1);
	delay1 += delayoffset;
	delay1 &= delaymask;
	delay1 <<= 2;
	int byteshift = r_shift(delay1, RES_MAX - res);
	cp -= byteshift;
	if (dpf) {
		int delay2 = ((ls->bplcon1 & 0xf0) >> 4) | ((ls->bplcon1 & 0xc000) >> 10);
		delay2 += delayoffset;
		delay2 &= delaymask;
		delay2 <<= 2;
		int byteshift2 = r_shift(delay2, RES_MAX - res);
		cp2 -= byteshift2;
		// different bitplane delay in DPF? Merge them.
		if (cp != cp2) {
			uae_u8 *dpout = (uae_u8*)(dpf_chunky_out + 1024);
			for (int i = 0; i < len * 8 + 7; i++) {
				uae_u32 pix0 = ((uae_u32*)cp)[i];
				uae_u32 pix1 = ((uae_u32*)cp2)[i];
				uae_u32 c = (pix0 & 0x55555555) | (pix1 & 0xaaaaaaaa);
				((uae_u32*)dpout)[i] = c;
			}
			cp = dpout;
		}
	}

#ifdef AMIBERRY
	{
		int delay_min = delay1;
		int delay_max = delay1;
		if (dpf) {
			int delay2 = ((ls->bplcon1 & 0xf0) >> 4) | ((ls->bplcon1 & 0xc000) >> 10);
			delay2 = ((delay2 + delayoffset) & delaymask) << 2;
			delay_min = std::min(delay_min, delay2);
			delay_max = std::max(delay_max, delay2);
		}
		// AGA BPLCON1 subpixel scrolling shifts the rendered data right by up to
		// three superhires pixels below, which extends the picture's right edge.
		int subpix_shift = 0;
		if (doubling >= 0) {
			const int subpix = (ls->bplcon1 & 0x0300) >> 8;
			subpix_shift = (doubling == 0 ? subpix >> hresolution_inv : subpix) << hresolution_inv;
		}
		const int start = ls->bpl1dat_trigger_offset + (1 << RES_MAX);
		track_autoscale_picture_span(start + delay_min,
			start + delay_max + subpix_shift + ((ls->bpllen * 8) << (RES_MAX - res)));
	}
#endif

	int hbstrt_offset = ls->hbstrt_offset >> rshift;
	int hbstop_offset = ls->hbstop_offset >> rshift;
	if (ls->strlong_seen && ls->lol) {
		hbstrt_offset += 4 >> rshift;
	}

	// negative checks are needed to handle always-on HDIW
	int hstop_offset_adjusted = ls->hstop_offset;
	if (ls->bpl1dat_trigger_offset >= 0) {
		int bpl_end = ls->bpl1dat_trigger_offset + (1 << RES_MAX) + (ls->bpllen * 32 + byteshift * 4);
		if (hstop_offset_adjusted < 0 || hstop_offset_adjusted > bpl_end) {
			hstop_offset_adjusted = bpl_end;
		}
	}
	int hstrt_offset = ls->hstrt_offset < 0 || ls->hstop_offset < 0 || (ls->hstrt_offset >> rshift) >= hbstrt_offset ? hbstop_offset : ls->hstrt_offset >> rshift;
	int hstop_offset = hstop_offset_adjusted < 0 || (hstop_offset_adjusted >> rshift) >= hbstrt_offset ? hbstrt_offset : hstop_offset_adjusted >> rshift;
	int bpl1dat_trigger_offset = (ls->bpl1dat_trigger_offset + (1 << RES_MAX)) >> rshift;
	int draw_start = 0;
	int draw_end = ls->internal_pixel_cnt >> rshift;
	int draw_startoffset = ls->internal_pixel_start_cnt >> rshift;

#if 0
	if (gfx_ypos == 100)
		write_log("%p %03d %03d %03d %03d %03d %03d %03d %03d %03d %03d\n",
			buf1p, gfx_ypos, hbstop_offset, hbstrt_offset, hstrt_offset, hstop_offset, bpl1dat_trigger_offset, draw_start, draw_end, draw_startoffset, delayoffset);
#endif

	int cpadd = doubling < 0 ? (doubling < -1 ? 2 : 1) : 0;
	int bufadd = doubling > 0 ? (doubling > 1 ? 2 : 1) : 0;

	if (denise_ecsshres) {
		cpadd += 2;
	}

	// subpixel handling
	int subpix = (ls->bplcon1 & 0x0300) >> 8;
	int cpadds[4] = { 0, 0, 0, 0 };
	if (doubling < 0) {
		cpadds[0] = 1 << cpadd;
		subpix = 0;
	} else if (doubling == 0) {
		cpadds[0] = 1 << cpadd;
		subpix >>= hresolution_inv;
		cp -= subpix;
		cp2 -= subpix;
	} else if (doubling == 1) {
		if (subpix & 2) {
			cp--;
			cpadds[1] = 1 << cpadd;
		} else {
			cpadds[1] = 1 << cpadd;
		}
		if (subpix & 1) {
			cpadds[0] = 1 << cpadd;
			cpadds[1] = 0;
		}
	} else {
		if (subpix & 2) {
			cp--;
			cpadds[3] = 1 << cpadd;
		} else {
			cpadds[3] = 1 << cpadd;
		}
		if (subpix & 1) {
			cpadds[1] = 1 << cpadd;
			cpadds[3] = 0;
		}
	}

#if 1
	
	buf1 = buf1p;
	buf2 = buf2p;
	gbuf = gbufp;

	// if horizontal shift is large enough to skip part of hdiw or bitplane, draw them to temp buffer.
	if (draw_startoffset > bpl1dat_trigger_offset || draw_startoffset > hbstop_offset || draw_startoffset > hstrt_offset) {
		buf1 = (uae_u32*)row_tmp8;
		buf2 = (uae_u32*)row_tmp8;
		gbuf = row_tmp8;
		int end = draw_startoffset;
		int cnt = ltsf_init(draw_start, draw_startoffset, &end, hbstrt_offset, hbstop_offset, bpl1dat_trigger_offset, row_tmp8 + sizeof(row_tmp8), buf1);
		ltsf(cnt, end, hbstrt_offset, hbstop_offset, hstrt_offset, hstop_offset, bpl1dat_trigger_offset,
			planecnt, bgcol, &cp, &cp2, 1 << cpadd, cpadds, 1 << bufadd, ls);
		draw_start = draw_startoffset;
		buf1 = buf1p;
		buf2 = buf2p;
		gbuf = gbufp;
	}
	if (full_line_draw) {
		draw_blank_start(hbstop_offset);
	}
	int cnt = ltsf_init(draw_start, draw_startoffset, &draw_end, hbstrt_offset, hbstop_offset, bpl1dat_trigger_offset, xlinebuffer_end, buf1);
	ltsf(cnt, draw_end, hbstrt_offset, hbstop_offset, hstrt_offset, hstop_offset, bpl1dat_trigger_offset,
		planecnt, bgcol, &cp, &cp2, 1 << cpadd, cpadds, 1 << bufadd, ls);

#if 0
	*buf1++ = 0;
	*buf1++ = 0;
	*buf2++ = 0;
	*buf2++ = 0;
#endif

	if (full_line_draw) {
		draw_blank_end();
	}

	if (ham && visible_left_start > visible_left_border) {
		hbstop_offset += visible_left_start - visible_left_border;
		const int width = hbstop_offset - draw_startoffset - (1 << hresolution);
		if (width > 0) {
			const bool defer = denise_defer_blanks();
			const int first = addrdiff(buf1p, reinterpret_cast<uae_u32 *>(xlinebuffer_start));
			blank_row_edge(gfx_ypos, blank_ham_left, first, first + width,
				xlinebuffer_start, xlinebuffer_end, defer, gbufp != nullptr);
			if (buf2p) {
				const int second = addrdiff(buf2p, reinterpret_cast<uae_u32 *>(xlinebuffer2_start));
				blank_row_edge(gfx_ypos + 1, blank_ham_left, second, second + width,
					xlinebuffer2_start, xlinebuffer2_end, defer, false);
			}
		}
	}

	// clear some more bytes to clear possible lightpen cursor graphics
	if (need_genlock_data && gbuf) {
		int max = addrdiff(xlinebuffer_genlock_end, gbuf);
		if (max > 0) {
			int total = GENLOCK_EXTRA_CLEAR;
			if (total > max) {
				total = max;
			}
			memset(gbuf, 0xff, total);
		}
	}

	edgeblanking(gfx_ypos, ls->hbstrt_offset, ls->hbstop_offset, ls->internal_pixel_start_cnt, ls->strlong_seen, ls->lol, ls->lol_shift_prev);

	if (ls->hstop_offset > diwlastword_total && ls->bpl1dat_trigger_offset >= 0) {
		diwlastword_total = ls->hstop_offset;
	}
	if (ls->hstrt_offset < diwfirstword_total && ls->bpl1dat_trigger_offset >= 0) {
		diwfirstword_total = ls->hstrt_offset;
	}

#else

	int cnt = draw_start;

	if (hstrt_offset > bpl1dat_trigger_offset) {
		int d = hstrt_offset - bpl1dat_trigger_offset;
		cp += cpadd * d;
	}
	cnt = draw_startoffset;
	if (cnt < hbstop_offset) {
		int d = hbstop_offset - cnt;
		buf1 += bufadd * d;
		buf2 += bufadd * d;
		cnt = hbstop_offset;
	}
	if (draw_end > hbstrt_offset) {
		draw_end = hbstrt_offset;
	}

	while (cnt < draw_end) {
		if (cnt < bpl1dat_trigger_offset || cnt < hstrt_offset || cnt >= hstop_offset) {
			*buf1++ = bgcol;
			*buf2++ = bgcol;
		}
		if (cnt >= bpl1dat_trigger_offset && cnt >= hstrt_offset && cnt < hstop_offset) {
			uae_u8 c;
			uae_u32 col;
			c = *cp;
			cp += cpadds[0];
			c ^= bxor;
			col = colors_aga[c];
			*buf1++ = col;
			*buf2++ = col;
		}
		cnt += bufadd;
	}
#endif

}

#define RB restore_u8()
#define SRB restore_s8()
#define RW restore_u16()
#define RL restore_u32()
#define RQ restore_u64()
#define SB save_u8
#define SW save_u16
#define SL save_u32
#define SQ save_u64

uae_u16 save_custom_bpl_dat(int num)
{
	return bplxdat[num];
}
void restore_custom_bpl_dat(int num, uae_u16 dat)
{
	bplxdat[num] = dat;
}

uae_u8 *save_custom_bpl(size_t *len, uae_u8 *dstptr)
{
	uae_u8 *dstbak, *dst;

	if (dstptr)
		dstbak = dst = dstptr;
	else
		dstbak = dst = xmalloc(uae_u8, 8 * 64);

	SL(1);
	for (int i = 0; i < 8; i++) {
		SL(bplxdat[i]);
		SL(bplxdat2[i]);
		SL(bplxdat3[i]);
		SQ(bplxdat_64[i]);
		SQ(bplxdat2_64[i]);
		SQ(bplxdat3_64[i]);
	}

	*len = dst - dstbak;
	return dstbak;
}

uae_u8 *restore_custom_bpl(uae_u8 *src)
{
	uae_u32 v = RL;

	for (int i = 0; i < 8; i++) {
		bplxdat[i] = RL;
		bplxdat2[i] = RL;
		bplxdat3[i] = RL;
		bplxdat_64[i] = RQ;
		bplxdat2_64[i] = RQ;
		bplxdat3_64[i] = RQ;
	}

	return src;
}

uae_u8 *save_custom_sprite_denise(int num, uae_u8 *dst)
{
	struct denise_spr *s = &dspr[num];

	if (aga_mode) {
		SW(s->dataa64 >> 48);
		SW(s->datab64 >> 48);
		SW((uae_u16)(s->dataa64 >> 32));
		SW((uae_u16)(s->datab64 >> 32));
		SW((uae_u16)(s->dataa64 >> 16));
		SW((uae_u16)(s->datab64 >> 16));
		SW((uae_u16)(s->dataa64 >>  0));
		SW((uae_u16)(s->datab64 >>  0));
	} else {
		SW(s->dataa);
		SW(s->datab);
		SW(0);
		SW(0);
		SW(0);
		SW(0);
		SW(0);
		SW(0);
	}
	uae_u8 f = (s->armed ? 1 : 0) | (denise_sprfmode << 1);
	SB(f);

	return dst;
}

uae_u8 *restore_custom_sprite_denise(int num, uae_u8 *src, uae_u16 pos, uae_u16 ctl)
{
	struct denise_spr *s = &dspr[num];
	uae_u16 data[4], datb[4];

	sprwrite(num * 8 + 0, pos);
	sprwrite(num * 8 + 2, ctl);

	data[0] = RW;
	datb[0] = RW;
	data[1] = RW;
	datb[1] = RW;
	data[2] = RW;
	datb[2] = RW;
	data[3] = RW;
	datb[3] = RW;

	uae_u8 f = RB;
	int armed = f & 1;
	s->dataa = data[0];
	s->datab = datb[0];
	s->dataa64 = (data[0] << 16) | (data[1]);
	s->datab64 = (datb[0] << 16) | (datb[1]);
	spr_arm(s, armed);

	if (aga_mode) {
		s->dataa64 <<= 32;
		s->datab64 <<= 32;
		s->dataa64 |= (data[2] << 16) | (data[3]);
		s->datab64 |= (datb[2] << 16) | (datb[3]);
	}

	s->dataa64_delayed = s->dataa64;
	s->datab64_delayed = s->datab64;

	return src;
}

static void updatelinedata(int addlvp)
{
	this_line = &temp_line;
	this_line->vpos = vpos;
	this_line->linear_vpos = linear_vpos_start + addlvp;
	this_line->linear_vpos_vb_start = linear_vpos_vb_start;
	this_line->linear_vpos_vb_end = linear_vpos_vb_end;
}

static constexpr uae_u64 DENISE_READ_SPIN_NS = 32000;

static void wait_denise_read_sem(void)
{
	if (uae_sem_trywait(&read_sem) == 0) {
		return;
	}
	const uae_u64 start = SDL_GetTicksNS();
	while (SDL_GetTicksNS() - start < DENISE_READ_SPIN_NS) {
		SDL_CPUPauseInstruction();
		if (uae_sem_trywait(&read_sem) == 0) {
			return;
		}
	}
	uae_sem_trywait_delay(&read_sem, 500);
}

static bool waitqueue_nolock(void)
{
	while (((rga_queue_write + 1) & DENISE_RGA_SLOT_CHUNKS_MASK) == (rga_queue_read & DENISE_RGA_SLOT_CHUNKS_MASK)) {
		wait_denise_read_sem();
	}
	return true;
}
static bool waitqueue(int id)
{
	if (quit_program) {
		return false;
	}
	if (!thread_debug_lock) {
		write_log("Denise queue without lock! id=%d\n", id);
		return false;
	}
	waitqueue_nolock();
	return true;
}
static void addtowritequeue(void)
{
	atomic_inc(&rga_queue_write);

	uae_sem_post(&write_sem);
}

static bool multithread_denise_active(void)
{
	return MULTITHREADED_DENISE && denise_thread_state == 1;
}

void draw_denise_border_line_fast_queue(int gfx_ypos, bool blank, enum nln_how how, struct linestate *ls)
{
#ifdef AMIBERRY
	perf_lines.fast++;
#endif
	if (multithread_denise_active()) {
		
		if (!waitqueue(2)) {
			return;
		}

		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->gfx_ypos = gfx_ypos;
		q->blanked = blank;
		q->how = how;
		q->ls = ls;
		q->type = 2;
		q->vpos = vpos;
		q->linear_vpos = linear_vpos_start + 1;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;

		addtowritequeue();

	} else {
	
		updatelinedata(1);
		draw_denise_border_line_fast(gfx_ypos, blank, how, ls);
	
	}
}

void draw_denise_bitplane_line_fast_queue(int gfx_ypos, enum nln_how how, struct linestate *ls)
{
#ifdef AMIBERRY
	perf_lines.fast++;
#endif
	if (multithread_denise_active()) {
		
		if (!waitqueue(1)) {
			return;
		}

		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->gfx_ypos = gfx_ypos;
		q->how = how;
		q->ls = ls;
		q->type = 1;
		q->vpos = vpos;
		q->linear_vpos = linear_vpos_start + 1;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;

		addtowritequeue();

	} else {
	
		updatelinedata(1);
		draw_denise_bitplane_line_fast(gfx_ypos, how, ls);
	
	}
}

void quick_denise_rga_queue(uae_u32 linecnt, int startpos, int endpos)
{
	if (multithread_denise_active()) {

		if (!waitqueue(3)) {
			return;
		}

		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->linecnt = linecnt;
		q->startpos = startpos;
		q->endpos = endpos;
		q->type = 3;
		q->vpos = vpos;
		q->linear_vpos = linear_vpos_start;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;

		addtowritequeue();
	
	} else {

		updatelinedata(0);
		quick_denise_rga(linecnt, startpos, endpos);
	
	}
}

void denise_handle_quick_strobe_queue(uae_u16 strobe, int strobe_pos, int endpos)
{
	if (multithread_denise_active()) {

		if (!waitqueue_nolock()) {
			return;
		}

		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->strobe = strobe;
		q->strobe_pos = strobe_pos;
		q->endpos = endpos;
		q->type = 4;
		q->vpos = vpos;
		q->linear_vpos = linear_vpos_start;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;

		addtowritequeue();

	} else {

		updatelinedata(0);
		denise_handle_quick_strobe(strobe, strobe_pos, endpos);
		update_overlapped_cycles(endpos);

	}
}

void draw_denise_line_queue(int gfx_ypos, nln_how how, uae_u32 linecnt, int startpos, int endpos, int startcycle, int endcycle, int skip_start, int skip_end, int dtotal,
	int calib_start, int calib_len, bool lol, int hdelay, bool blanked, uae_s8 borderline, bool finalseg, struct linestate *ls)
{
#ifdef AMIBERRY
	perf_lines.full++;
#endif
	if (multithread_denise_active()) {

		if (!waitqueue(0)) {
			return;
		}

		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->type = 0;
		q->gfx_ypos = gfx_ypos;
		q->how = how;
		q->linecnt = linecnt;
		q->startpos = startpos;
		q->endpos = endpos;
		q->startcycle = startcycle;
		q->endcycle = endcycle;
		q->skip_start = skip_start;
		q->skip_end = skip_end;
		q->dtotal = dtotal;
		q->calib_start = calib_start;
		q->calib_len = calib_len;
		q->lol = lol;
		q->ls = ls;
		q->vpos = vpos;
		q->hdelay = hdelay;
		q->blanked = blanked;
		q->borderline = borderline;
		q->finalseg = finalseg;
		q->linear_vpos = linear_vpos_start;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;

		addtowritequeue();

	} else {

		updatelinedata(0);
		draw_denise_line(gfx_ypos, how, linecnt, startpos, startcycle, endcycle, skip_start, skip_end, dtotal, calib_start, calib_len, lol, hdelay, blanked, borderline, finalseg, ls);
		if (finalseg) {
			update_overlapped_cycles(endpos);
		}

	}
}

void draw_denise_vsync_queue(int erase)
{
	if (multithread_denise_active()) {

		if (!waitqueue_nolock()) {
			return;
		}
		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->type = 5;
		q->erase = erase;
		q->vpos = vpos;
		q->linear_vpos = linear_vpos_start;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;

		addtowritequeue();

	} else {
	
		updatelinedata(0);
		draw_denise_vsync(erase);

	}
}

void denise_update_reg_queue(uae_u16 reg, uae_u64 v, uae_u32 linecnt)
{
	if (multithread_denise_active()) {

		if (!waitqueue_nolock()) {
			return;
		}
		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->type = 6;
		q->vpos = vpos;
		q->linear_vpos = linear_vpos_start;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;
		q->reg = reg;
		q->val = v;
		q->linecnt = linecnt;

		addtowritequeue();

	} else {

		updatelinedata(0);
		denise_update_reg(reg, v, linecnt);

	}
}

void denise_store_restore_registers_queue(bool store, uae_u32 linecnt)
{
	if (multithread_denise_active()) {

		if (!waitqueue(7)) {
			return;
		}
		struct denise_rga_queue *q = &rga_queue[rga_queue_write & DENISE_RGA_SLOT_CHUNKS_MASK];
		q->type = 7;
		q->vpos = vpos;
		q->linear_vpos = linear_vpos_start;
		q->linear_vpos_vb_start = linear_vpos_vb_start;
		q->linear_vpos_vb_end = linear_vpos_vb_end;
		q->val = store ? 1 : 0;
		q->linecnt = linecnt;

		addtowritequeue();

	} else {

		updatelinedata(0);
		if (store) {
			denise_store_registers();
		} else {
			denise_restore_registers();
		}
	}
}

void draw_denise_line_queue_flush(void)
{
	if (multithread_denise_active()) {

		for (;;) {
			if (rga_queue_read == rga_queue_write) {
				return;
			}
			uae_sem_trywait_delay(&read_sem, 500);
		}

	}
}

void set_multithreaded_denise(const bool enabled)
{
	if (multithread_enabled == static_cast<int>(enabled))
		return;
	draw_denise_line_queue_flush();
	multithread_enabled = enabled;
}
