/* SPDX-License-Identifier: GPL-3.0-or-later
 * Deliberately disabled diagnostics in player builds. No history storage,
 * environment parsing, recording or listener is present. Functional XFB
 * publication accounting remains implemented outside this build selection.
 */
#include <stdio.h>
u32 gcn_watch_lo=0,gcn_watch_len=0;
void gcn_rings_init(void) {}
void gcn_rings_reset(void) {}
void gcn_ring_mmio(u32 pc,u32 addr,u32 value,u8 size,u8 rw,u8 mapped) {}
void gcn_ring_block_ex(u32 pc,u32 lr,u32 ctr,u32 srr0,u32 srr1,u32 msr,u32 exception) {}
void gcn_ring_gpr_probe(CPUState* cpu,u32 pc,const u32 gpr[32],u32 lr,u32 ctr,u32 cr,u32 xer,u32 fpscr) {}
void gcn_ring_event(u16 kind,u32 detail,u32 aux,u32 pc) {}
void gcn_ring_fifo(u32 pc,u32 wptr,const u8* data32) {}
void gcn_ring_memcard(u32 pc,u8 channel,u8 cs,u8 command,u8 rw,u8 dma,u32 address,u32 length,u32 data) {}
u64 gcn_ring_block_index(void) {return 0;}
int gcn_ring_history_enabled(void) {return 0;}
int gcn_ring_pc_seen(u32 pc) {return 0;}
int gcn_ring_fifo_find(u32 phys,u64* seq,u32* pc,u64* block,u8 out[32]) {return 0;}
void gcn_ring_block_dump_stderr(int max_entries) {}
void gcn_ring_psq(u32 cia,u32 ea,u32 ps0,u32 ps1,u8 is_store) {}
void gcn_ring_psq_dump_stderr(int max_entries) {}
void gcn_ring_psq_value_trace(const u32* words,int nwords,int max_print) {}
void gcn_ring_psq_dump_pc_range(u32 pc_lo,u32 pc_hi,int max_entries) {}
void gcn_ring_psq_dump_around_watched_store(int radius) {}
void gcn_ring_watch_init(void) {}
void gcn_ring_watch_hit(u32 ea,u64 value,u32 size,u32 cia) {}
void gcn_ring_watch_hit_span(u32 ea,u32 len,u32 tag) {}
void gcn_ring_watch_dump_stderr(int max_entries) {}
void gcn_ring_event_dump_stderr(int max_entries) {}
static int disabled_json(char* out,int cap) {
    if(!out || cap<=0)return -1;
    const int count=snprintf(out,(size_t)cap,"{\"enabled\":false,\"entries\":[],\"count\":0}\n");
    return count<0 || count>=cap?-1:count;
}
int gcn_ring_mmio_json(char* out,int cap,int max_entries,u32 addr_filter,int have_filter,int rw_filter) {return disabled_json(out,cap);}
int gcn_ring_block_json(char* out,int cap,int max_entries) {return disabled_json(out,cap);}
int gcn_ring_gpr_probe_json(char* out,int cap,int max_entries) {return disabled_json(out,cap);}
int gcn_ring_event_json(char* out,int cap,int max_entries) {return disabled_json(out,cap);}
int gcn_ring_fifo_json(char* out,int cap,int max_entries) {return disabled_json(out,cap);}
int gcn_ring_memcard_json(char* out,int cap,int max_entries) {return disabled_json(out,cap);}
