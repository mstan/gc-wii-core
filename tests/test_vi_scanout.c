/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Every VI presenter samples the framebuffer at the start of active video:
 * the scanout hook and the GCN_WINDOW host presenter alike. Host input/status
 * observation keeps the retrace boundary. Geometry used throughout: EQU=1,
 * ACV=2, odd PRB=4/PSB=1, even PRB=5/PSB=0, 18 cycles per halfline. Each
 * field has 12 halflines; boundaries are halflines 0 and 12, active video
 * starts at halflines 7 and 20. Tick n retires halfline (n-1) mod 24.
 */
#include "cpu/cpu.h"
#include "vi/vi.h"

#include <stdio.h>
#include <stdlib.h>

/* Unlike assert, this survives NDEBUG release test builds. */
#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); exit(1); } } while (0)

enum { CAPACITY = 16 };
static GcnVi vi;
static u8 ram[4096];
static CPUState cpu = {.ram = ram, .ram_size = sizeof ram};
static u64 generation;           /* completed XFB copies (LLE GX counter) */
static unsigned fields, scanouts, presents, polls;
static u32 scanout_address[CAPACITY], scanout_halfline[CAPACITY];
static u32 present_address[CAPACITY], present_width[CAPACITY], present_halfline[CAPACITY];
static u32 poll_halfline[CAPACITY];

void gcn_ring_event(u16 kind, u32 detail, u32 aux, u32 pc) {
    (void)kind; (void)detail; (void)aux; (void)pc;
}
int gcn_host_window_enabled(void) { return 1; }
int gcn_present_stats_enabled(void) { return 0; }
void gcn_gx_xfb_read_begin(void) {}
void gcn_gx_xfb_read_end(void) {}
u64 gcn_gx_xfb_generation(void) { return generation; }
void gcn_host_window_present(const u8* xfb, u32 width, u32 height, u32 stride) {
    (void)height; (void)stride;
    CHECK(presents < CAPACITY);
    present_address[presents] = (u32)(xfb - ram);
    present_width[presents] = width;
    present_halfline[presents++] = vi.half_line_count;
}
int gcn_host_window_quit_requested(void) {
    CHECK(polls < CAPACITY);
    poll_halfline[polls++] = vi.half_line_count;
    return 0;
}

static void field_edge(void* user, double seconds) {
    (void)user;
    CHECK(seconds > 0.0);
    ++fields;
}
static void scanout_edge(void* user) {
    (void)user;
    u32 width, height, stride;
    CHECK(scanouts < CAPACITY);
    const int shown = gcn_vi_xfb_info(&scanout_address[scanouts], &width, &height, &stride);
    CHECK(shown);
    scanout_halfline[scanouts++] = vi.half_line_count;
}

static void set_u32(u32 offset, u32 value) {
    vi.reg[offset >> 1] = (u16)(value >> 16);
    vi.reg[(offset + 2u) >> 1] = (u16)value;
}

static const u32 no_poll = UINT32_MAX;
static void reset(bool skipped_beam, u16 vtr) {
    gcn_vi_init(&vi);
    gcn_vi_set_cpu(&vi, &cpu);
    vi.reg[GCN_VI_VTR >> 1] = vtr;
    vi.reg[GCN_VI_HTR0_LO >> 1] = 1u;
    vi.reg[GCN_VI_VTO_HI >> 1] = 1u;
    vi.reg[GCN_VI_VTO_LO >> 1] = 4u;
    vi.reg[GCN_VI_VTE_HI >> 1] = 0u;
    vi.reg[GCN_VI_VTE_LO >> 1] = 5u;
    vi.reg[0x48u >> 1] = 0x0101u;       /* WPL=1, STD=1: 16x2, stride 32 */
    set_u32(GCN_VI_FB_LEFT_TOP_HI, 0x20u);
    gcn_vi_set_field_hook(&vi, field_edge, NULL);
    gcn_vi_set_scanout_hook(&vi, scanout_edge, NULL);
    if (skipped_beam) gcn_vi_set_si_poll_schedule(&vi, &no_poll);
    fields = scanouts = presents = polls = 0;
    ++generation;                       /* every case starts from a new copy */
}
static void run(u32 ticks) { gcn_vi_tick((u64)ticks * 18u); }

/* A 30 fps title shows one image for two fields: one present, at active
 * video, and one boundary input observation for that generation. */
static void same_image_two_fields(bool skipped) {
    reset(skipped, 0x0021u);
    run(8);
    CHECK(fields == 1 && polls == 1 && poll_halfline[0] == 0);
    CHECK(scanouts == 1 && scanout_halfline[0] == 7);
    CHECK(presents == 1 && present_halfline[0] == 7 && present_address[0] == 0x20u);
    run(21);
    CHECK(fields == 2 && scanouts == 2 && scanout_halfline[1] == 20);
    CHECK(presents == 1 && polls == 1);
}

/* Double buffering: the retrace handler flips to an XFB that was copied
 * earlier. No new copy completes, but the newly scanned buffer is shown. */
static void flip_without_new_copy(bool skipped) {
    reset(skipped, 0x0021u);
    run(13);
    CHECK(fields == 2 && presents == 1 && present_address[0] == 0x20u);
    set_u32(GCN_VI_FB_LEFT_TOP_HI, 0x60u);      /* during blanking */
    run(21);
    CHECK(scanouts == 2 && scanout_address[1] == 0x60u);
    CHECK(presents == 2 && present_address[1] == 0x60u && present_halfline[1] == 20);
    CHECK(polls == 1);                          /* no new generation */
}

/* Fields with no copy and an unchanged framebuffer present nothing new. */
static void field_without_copy(bool skipped) {
    reset(skipped, 0x0021u);
    run(8);
    CHECK(presents == 1 && polls == 1);
    run(45);
    CHECK(fields == 4 && scanouts == 4);
    CHECK(scanout_halfline[2] == 7 && scanout_halfline[3] == 20);
    CHECK(presents == 1 && polls == 1);
}

/* ACV=0: no active video, so no scanout and nothing to present or poll for
 * the presenter; field pacing continues. Fields are 8 halflines here. */
static void active_video_off(bool skipped) {
    reset(skipped, 0x0001u);
    run(32);
    CHECK(fields == 4);
    CHECK(scanouts == 0 && presents == 0 && polls == 0);
}

/* A mode and framebuffer written during blanking, after the retrace, are what
 * active video shows; the boundary observed the previous configuration. */
static void mode_write_during_blanking(bool skipped) {
    reset(skipped, 0x0021u);
    run(1);
    CHECK(fields == 1 && polls == 1 && presents == 0 && scanouts == 0);
    vi.reg[0x48u >> 1] = 0x0202u;               /* WPL=2, STD=2: 32x2, stride 64 */
    set_u32(GCN_VI_FB_LEFT_TOP_HI, 0x100u);
    run(8);
    CHECK(scanouts == 1 && scanout_address[0] == 0x100u && scanout_halfline[0] == 7);
    CHECK(presents == 1 && present_address[0] == 0x100u && present_width[0] == 32u);
}

int main(void) {
    for (int skipped = 0; skipped < 2; ++skipped) {
        same_image_two_fields(skipped != 0);
        flip_without_new_copy(skipped != 0);
        field_without_copy(skipped != 0);
        active_video_off(skipped != 0);
        mode_write_during_blanking(skipped != 0);
    }
    puts("vi scanout presentation: ok");
    return 0;
}
