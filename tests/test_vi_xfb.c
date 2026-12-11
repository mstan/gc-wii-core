#include "vi/vi.h"

#include <assert.h>
#include <stdio.h>

/* Keep geometry and beam observation independent of the GX/window runtime. */
void gcn_ring_event(u16 kind, u32 detail, u32 aux, u32 pc) {
    (void)kind; (void)detail; (void)aux; (void)pc;
}
int gcn_host_window_enabled(void) { return 0; }
int gcn_host_window_quit_requested(void) { return 0; }
void gcn_host_window_present(const u8* xfb, u32 width, u32 height, u32 stride) {
    (void)xfb; (void)width; (void)height; (void)stride;
}
/* GCN_PRESENT_STATS=1 cached flag (also owned by host_window.c, see its doc
 * comment) — inert here for the same reason as gcn_host_window_enabled above. */
int gcn_present_stats_enabled(void) { return 0; }
void gcn_gx_xfb_read_begin(void) {}
void gcn_gx_xfb_read_end(void) {}
u64 gcn_gx_xfb_generation(void) { return 0; }

static void set_u32(GcnVi* vi, u32 offset, u32 value) {
    vi->reg[offset >> 1] = (u16)(value >> 16);
    vi->reg[(offset + 2u) >> 1] = (u16)value;
}

static void expect_info(u32 expected_addr, u32 expected_width,
                        u32 expected_height, u32 expected_stride) {
    u32 addr, width, height, stride;
    assert(gcn_vi_xfb_info(&addr, &width, &height, &stride));
    assert(addr == expected_addr);
    assert(width == expected_width);
    assert(height == expected_height);
    assert(stride == expected_stride);
}

static unsigned field_edges, scanout_edges;
static u32 scanout_addresses[2];
static u64 scanout_cycles[2];
static void field_edge(void* user, double seconds) {
    (void)user;
    assert(seconds > 0.0);
    ++field_edges;
}
static void scanout_edge(void* user) {
    GcnVi* vi = user;
    u32 width, height, stride;
    assert(scanout_edges < 2);
    assert(gcn_vi_xfb_info(&scanout_addresses[scanout_edges], &width, &height, &stride));
    scanout_cycles[scanout_edges++] = vi->last_cycles;
}
static void check_scanout_boundary(bool skipped_beam) {
    GcnVi vi;
    const u32 next_si = UINT32_MAX;
    gcn_vi_init(&vi);
    vi.reg[GCN_VI_VTR >> 1] = 0x0021u; /* EQU=1, ACV=2 */
    vi.reg[GCN_VI_HTR0_LO >> 1] = 1u; /* 18 CPU cycles/halfline */
    vi.reg[GCN_VI_VTO_HI >> 1] = 1u;
    vi.reg[GCN_VI_VTO_LO >> 1] = 4u;
    vi.reg[GCN_VI_VTE_HI >> 1] = 0u;
    vi.reg[GCN_VI_VTE_LO >> 1] = 5u;
    vi.reg[0x48u >> 1] = 0x0101u;
    field_edges = scanout_edges = 0;
    gcn_vi_set_field_hook(&vi, field_edge, NULL);
    gcn_vi_set_scanout_hook(&vi, scanout_edge, &vi);
    if(skipped_beam)gcn_vi_set_si_poll_schedule(&vi, &next_si);
    set_u32(&vi, GCN_VI_FB_LEFT_TOP_HI, 0x20u);
    gcn_vi_tick(18u);
    assert(field_edges == 1 && scanout_edges == 0);
    /* A retrace-handler update during blanking belongs to this scanout. */
    set_u32(&vi, GCN_VI_FB_LEFT_TOP_HI, 0x40u);
    gcn_vi_tick(7u*18u);
    assert(scanout_edges == 0);
    gcn_vi_tick(8u*18u);
    assert(scanout_edges == 1 && scanout_addresses[0] == 0x40u);
    assert(scanout_cycles[0] == 8u*18u);
    gcn_vi_tick(13u*18u);
    assert(field_edges == 2 && scanout_edges == 1);
    set_u32(&vi, GCN_VI_FB_LEFT_TOP_HI, 0x60u);
    gcn_vi_tick(21u*18u);
    assert(scanout_edges == 2 && scanout_addresses[1] == 0x60u);
    assert(scanout_cycles[1] == 21u*18u);
}

int main(void) {
    GcnVi vi;
    gcn_vi_init(&vi);

    const u32 base = 0x004C8EC0u;
    const u32 line_stride = 640u * 2u;
    vi.reg[GCN_VI_VTR >> 1] = 0x0F06u;       /* EQU=6, ACV=240 */
    vi.reg[GCN_VI_VTO_HI >> 1] = 5u;
    vi.reg[GCN_VI_VTO_LO >> 1] = 502u;
    vi.reg[GCN_VI_VTE_HI >> 1] = 4u;
    vi.reg[GCN_VI_VTE_LO >> 1] = 503u;
    vi.reg[0x48u >> 1] = 0x2850u;            /* WPL=40, STD=80 */
    set_u32(&vi, GCN_VI_FB_LEFT_TOP_HI, base);
    set_u32(&vi, GCN_VI_FB_LEFT_BOTTOM_HI, base + line_stride);

    /* Wind Waker's ordinary interlaced layout: reconstruct both 240-line
     * fields as the 640x480 XFB Dolphin presents by default. */
    expect_info(base, 640u, 480u, line_stride);

    /* A non-interlaced picture configuration retains literal field geometry. */
    vi.reg[0x48u >> 1] = 0x2828u;            /* WPL=40, STD=40 */
    expect_info(base, 640u, 240u, line_stride);

    /* The opposite PRB ordering makes top the second row. */
    vi.reg[0x48u >> 1] = 0x2850u;
    vi.reg[GCN_VI_VTO_LO >> 1] = 503u;
    vi.reg[GCN_VI_VTE_LO >> 1] = 502u;
    set_u32(&vi, GCN_VI_FB_LEFT_TOP_HI, base + line_stride);
    set_u32(&vi, GCN_VI_FB_LEFT_BOTTOM_HI, base);
    /* Reversing PRB alone makes the even field contain an even number of
     * halflines. Keep the literal field until its paired blanking is changed. */
    expect_info(base + line_stride, 640u, 240u, line_stride * 2u);
    vi.reg[GCN_VI_VTO_HI >> 1] = 4u;
    vi.reg[GCN_VI_VTE_HI >> 1] = 5u;
    expect_info(base, 640u, 480u, line_stride);

    /* POFF is shared by both field-base registers. */
    vi.reg[GCN_VI_VTO_HI >> 1] = 5u;
    vi.reg[GCN_VI_VTE_HI >> 1] = 4u;
    vi.reg[GCN_VI_VTO_LO >> 1] = 502u;
    vi.reg[GCN_VI_VTE_LO >> 1] = 503u;
    set_u32(&vi, GCN_VI_FB_LEFT_TOP_HI,
            0x10000000u | (base >> 5));
    set_u32(&vi, GCN_VI_FB_LEFT_BOTTOM_HI,
            (base + line_stride) >> 5);
    expect_info(base, 640u, 480u, line_stride);

    check_scanout_boundary(false);
    check_scanout_boundary(true);
    puts("vi xfb geometry and scanout boundary: ok");
    return 0;
}
