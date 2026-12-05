/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Native-first Gekko interpreter fallback and append-only miss capture.
 *
 * Decode and architectural semantics are shared with this repository's own
 * DolRecomp frontend/helpers. No ModernGekko or Dolphin CPU implementation is
 * used. This is a fallback beneath validated native candidates, never a boot
 * engine selected ahead of them.
 */
#include "cpu/interpreter.h"

/* decoder.h normally supplies the recompiler's byte-for-byte mirrored type
 * header. The runtime contract already included its identical mirror above;
 * suppress the duplicate inline helper definitions in this translation unit. */
#define DOLRECOMP_TYPES_H
#include "backend/ppc_cycles.h"
#include "cpu/native_code.h"
#include "cpu/title_module.h"
#include "cpu/overlay_module.h"
#include "debug/rings.h"
#include "frontend/decoder.h"
#include "memory/memory.h"
#include "util/crc32.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define GCN_ACCESS _access
#define GCN_MKDIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <unistd.h>
#define GCN_ACCESS access
#define GCN_MKDIR(path) mkdir((path), 0777)
#endif

#define MISS_CAP (1u << 19)
#define EDGE_CAP (1u << 18)
#define PAGE_SIZE 4096u
#define XER_SO 0x80000000u
#define XER_OV 0x40000000u
#define XER_CA 0x20000000u
#define XER_BC 0x0000007Fu
#define MSR_FP 0x00002000u

typedef struct {
    u32 pc;
    u32 crc;
    u8 used;
} MissKey;

typedef struct {
    u32 from;
    u32 to;
    u8 used;
} EdgeKey;

static MissKey s_misses[MISS_CAP];
static EdgeKey s_edges[EDGE_CAP];
static u64 s_instruction_count;
static u64 s_unique_miss_count;
static u64 s_edge_count;
static FILE* s_journal;
static char s_blob_dir[1024];
static int s_capture_initialized;
static int s_log_native_misses;

/* Fetch and speculative decode never use the data/device bus. In particular,
 * a cache-loop lookahead is not an executed guest memory access. */
static bool peek_instruction(CPUState* cpu,u32 address,u32* value) {
    if(address&3u)return false;
    u32 available=0;
    const u8* bytes=gcn_mem_resolve(cpu,address,&available);
    if((!bytes || available<4) && cpu->rom_window && address>=GCN_ROM_WINDOW_BASE) {
        const u32 offset=address-GCN_ROM_WINDOW_BASE;
        if(offset<=cpu->rom_window_size && cpu->rom_window_size-offset>=4)
            bytes=cpu->rom_window+offset,available=4;
    }
    if(!bytes || available<4)return false;
    *value=read_be32(bytes);return true;
}

static u32 hash_pair(u32 a, u32 b) {
    u32 x = a * 0x9E3779B1u ^ b * 0x85EBCA77u;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    return x;
}

static void capture_init(void) {
    if (s_capture_initialized)
        return;
    s_capture_initialized = 1;
    atexit(gcn_interpreter_shutdown);
    const char* log_native_misses = getenv("GCN_INTERP_LOG_NATIVE_MISSES");
    s_log_native_misses = log_native_misses && *log_native_misses &&
                           strcmp(log_native_misses, "0") != 0;
    const char* journal = getenv("GCN_INTERP_JOURNAL");
    const char* blobs = getenv("GCN_INTERP_BLOB_DIR");
    if (blobs && *blobs) {
        snprintf(s_blob_dir, sizeof s_blob_dir, "%s", blobs);
        if (GCN_ACCESS(s_blob_dir, 0) != 0 && GCN_MKDIR(s_blob_dir) != 0 &&
            errno != EEXIST) {
            fprintf(stderr, "[native-miss] cannot create blob directory '%s': %s\n",
                    s_blob_dir, strerror(errno));
            s_blob_dir[0] = '\0';
        }
    }
    if (journal && *journal) {
        s_journal = fopen(journal, "ab");
        if (!s_journal)
            fprintf(stderr, "[native-miss] cannot append journal '%s': %s\n",
                    journal, strerror(errno));
        else {
            fprintf(s_journal, "{\"version\":1,\"event\":\"capture_begin\"}\n");
            fflush(s_journal);
        }
    }
}

void gcn_interpreter_capture_begin(void) { capture_init(); }

static const u8* executable_page(CPUState* cpu, u32 pc, u32* page_out) {
    u32 phys = pc & 0x1FFFFFFFu;
    u32 page = pc & ~(PAGE_SIZE - 1u);
    if (phys < cpu->ram_size || (phys >= 0x10000000u && phys - 0x10000000u < cpu->mem2_size)) {
        u32 available;
        const u8* bytes=gcn_mem_resolve(cpu,page,&available);
        if(bytes && available>=PAGE_SIZE) {
            if (page_out) *page_out = page;
            return bytes;
        }
    }
    if (pc >= GCN_ROM_WINDOW_BASE && cpu->rom_window) {
        u32 off = pc - GCN_ROM_WINDOW_BASE;
        if ((off & ~(PAGE_SIZE - 1u)) + PAGE_SIZE <= cpu->rom_window_size) {
            if (page_out) *page_out = page;
            return cpu->rom_window + (off & ~(PAGE_SIZE - 1u));
        }
    }
    if (page_out) *page_out = page;
    return NULL;
}

/* --- native-miss page-CRC memo --------------------------------------
 *
 * The miss identity key is (pc, page CRC): the CRC distinguishes different
 * dynamically-written code that lands at the same pc. Recomputing a 4 KiB
 * CRC32 on EVERY miss made duplicate misses in interpreted hot loops cost
 * ~35K host cycles each (the 2026-08-03 WW route census attributed 27.2% of
 * all pc-attributed cycles to the three blocks of one dynamically-written
 * icbi loop at 0x812FFF80, almost all of it this hash). A page's content can
 * only change through the gcn_native_code_invalidate funnel (guest stores
 * via memory.c, device DMA, icbi via cpu_glue.c and the batch fast path), so
 * native_code.c keeps a read-and-clear per-page staleness bit set in that
 * same funnel and the CRC is recomputed exactly when a recompute could
 * return a different value -- identical identity semantics, no per-duplicate
 * hashing. ROM-window pages are immutable once loaded: seen-only memo.
 *
 * DELIBERATE identity refinement: plain loads/stores emitted by the
 * recompiler are inlined (generated_abi.h dolrecomp_mem_write*_fast) and do
 * NOT pass the funnel -- exactly as they do not touch the native-code fence.
 * A page identity therefore refreshes at icache-relevant boundaries (icbi,
 * dcbz, string/multiple/atomic stores, interpreted stores, DMA and device
 * RAM writes), not on every data store into a mixed code/data page. On the
 * WW route this drops ~3,900 junk (pc, crc) identities minted purely by
 * low-mem/heap data churn between misses, while the distinct missed-pc set
 * and every icbi-delimited code state stay bit-identical (verified
 * 2026-08-03: golden XFB chain unchanged, missed-pc sets equal). Guest code
 * written by plain stores and executed WITHOUT icbi keeps its old identity
 * here for the same reason it keeps executing stale native code: the
 * runtime models the un-invalidated icache, consistently. */
#define CRC_RAM_PAGE_CAP (GCN_NATIVE_RAM_LIMIT / PAGE_SIZE)
#define CRC_ROM_PAGE_CAP 1024u
static u32 s_page_crc[CRC_RAM_PAGE_CAP];
static u8 s_page_crc_seen[(CRC_RAM_PAGE_CAP + 7u) / 8u];
static u32 s_rom_page_crc[CRC_ROM_PAGE_CAP];
static u8 s_rom_page_crc_seen[(CRC_ROM_PAGE_CAP + 7u) / 8u];
static u64 s_page_crc_recomputes;

u64 gcn_interpreter_page_crc_recomputes(void) {
    return s_page_crc_recomputes;
}

static u32 miss_page_crc(CPUState* cpu, u32 pc, const u8* bytes) {
    if (!bytes)
        return 0u;
    u32 phys = pc & 0x1FFFFFFFu;
    if (phys < cpu->ram_size || (phys >= 0x10000000u && phys - 0x10000000u < cpu->mem2_size)) {
        u32 pidx = phys / PAGE_SIZE;
        u8 mask = (u8)(1u << (pidx & 7u));
        /* take FIRST: the read-and-clear must happen even when the page has
         * never been seen, so a pre-set stale bit doesn't linger. */
        bool stale = gcn_native_code_page_content_stale_take(pc);
        if (!stale && pidx < CRC_RAM_PAGE_CAP &&
            (s_page_crc_seen[pidx >> 3] & mask))
            return s_page_crc[pidx];
        u32 crc = gcn_crc32(bytes, PAGE_SIZE);
        s_page_crc_recomputes++;
        if (pidx < CRC_RAM_PAGE_CAP) {
            s_page_crc[pidx] = crc;
            s_page_crc_seen[pidx >> 3] |= mask;
        }
        return crc;
    }
    /* executable_page's ROM-window branch */
    u32 pidx = (pc - GCN_ROM_WINDOW_BASE) / PAGE_SIZE;
    u8 mask = (u8)(1u << (pidx & 7u));
    if (pidx < CRC_ROM_PAGE_CAP && (s_rom_page_crc_seen[pidx >> 3] & mask))
        return s_rom_page_crc[pidx];
    u32 crc = gcn_crc32(bytes, PAGE_SIZE);
    s_page_crc_recomputes++;
    if (pidx < CRC_ROM_PAGE_CAP) {
        s_rom_page_crc[pidx] = crc;
        s_rom_page_crc_seen[pidx >> 3] |= mask;
    }
    return crc;
}

static void write_page_blob(u32 page, u32 crc, const u8* bytes) {
    if (!bytes || !s_blob_dir[0])
        return;
    char path[1200];
    snprintf(path, sizeof path, "%s/%08X_%08X.bin", s_blob_dir, page, crc);
    if (GCN_ACCESS(path, 0) == 0)
        return;
    char temp[1240];
    snprintf(temp, sizeof temp, "%s.tmp.%lu", path,
             (unsigned long)(s_unique_miss_count & 0xFFFFFFFFu));
    FILE* out = fopen(temp, "wb");
    if (!out)
        return;
    int wrote = fwrite(bytes, 1, PAGE_SIZE, out) == PAGE_SIZE;
    int closed = fclose(out) == 0;
    if (!wrote || !closed) {
        remove(temp);
        return;
    }
    if (rename(temp, path) != 0)
        remove(temp);
}

int gcn_interpreter_note_native_miss(CPUState* cpu) {
    u32 raw;
    if(!peek_instruction(cpu,cpu->pc,&raw))return 0;
    capture_init();
    u32 page = 0;
    const u8* bytes = executable_page(cpu, cpu->pc, &page);
    u32 crc = miss_page_crc(cpu, cpu->pc, bytes);
    u32 slot = hash_pair(cpu->pc, crc) & (MISS_CAP - 1u);
    for (u32 probe = 0; probe < MISS_CAP; probe++) {
        MissKey* key = &s_misses[(slot + probe) & (MISS_CAP - 1u)];
        if (key->used && key->pc == cpu->pc && key->crc == crc)
            return 0;
        if (!key->used) {
            key->used = 1;
            key->pc = cpu->pc;
            key->crc = crc;
            break;
        }
        if (probe + 1u == MISS_CAP) {
            fprintf(stderr, "[native-miss] identity table exhausted\n");
            return 0;
        }
    }

    s_unique_miss_count++;
    PPCInst inst = ppc_decode(raw, cpu->pc);
    gcn_ring_event(GCN_EV_NATIVE_MISS, cpu->pc, crc, cpu->pc);
    if (s_log_native_misses) {
        fprintf(stderr,
                "[native-miss] #%llu pc=%08X lr=%08X cycles=%llu page=%08X "
                "crc32=%08X raw=%08X op=%s\n",
                (unsigned long long)s_unique_miss_count, cpu->pc, cpu->lr,
                (unsigned long long)cpu->cycles, page, crc, raw,
                ppc_op_name(inst.op));
        fflush(stderr);
    }

    write_page_blob(page, crc, bytes);
    if (s_journal) {
        fprintf(s_journal,
                "{\"version\":1,\"event\":\"native_miss\",\"seq\":%llu,"
                "\"pc\":%u,\"lr\":%u,\"cycles\":%llu,\"page\":%u,"
                "\"page_crc32\":\"%08x\",\"raw\":\"%08x\",\"op\":\"%s\"}\n",
                (unsigned long long)s_unique_miss_count, cpu->pc, cpu->lr,
                (unsigned long long)cpu->cycles, page, crc, raw,
                ppc_op_name(inst.op));
        fflush(s_journal);
    }
    return 1;
}

static void note_edge(u32 from, u32 to, u64 cycles) {
    if (to == from + 4u)
        return;
    u32 slot = hash_pair(from, to) & (EDGE_CAP - 1u);
    for (u32 probe = 0; probe < EDGE_CAP; probe++) {
        EdgeKey* key = &s_edges[(slot + probe) & (EDGE_CAP - 1u)];
        if (key->used && key->from == from && key->to == to)
            return;
        if (!key->used) {
            key->used = 1;
            key->from = from;
            key->to = to;
            break;
        }
        if (probe + 1u == EDGE_CAP)
            return;
    }
    s_edge_count++;
    gcn_ring_event(GCN_EV_INTERP_EDGE, from, to, from);
    if (s_journal) {
        fprintf(s_journal,
                "{\"version\":1,\"event\":\"interp_edge\",\"seq\":%llu,"
                "\"from\":%u,\"to\":%u,\"cycles\":%llu}\n",
                (unsigned long long)s_edge_count, from, to,
                (unsigned long long)cycles);
        fflush(s_journal);
    }
}

#include "powerpc/interpreter.inc"

/* --- interpreter-side batching of counted cache-maintenance loops ---
 *
 * BS1's post-DMA I/D-cache flush is the classic 3-instruction PowerPC idiom:
 *     loop:  <cache-op> 0,rX     ; icbi/dcbi/dcbf/dcbst/dcbtst/dcbt
 *            addi       rX,rX,32 ; advance one cache line
 *            bdnz       loop     ; BO=0x10 (ignore CR), branch back -8
 * Content validation correctly routes this to the interpreter (the AOT
 * snapshot has stale bytes at a DYNAMICALLY-WRITTEN address), but that means
 * paying dispatch.c's full per-block round trip (device ticks, ring log,
 * debug-server pump gate, ...) three times per iteration -- 622,592 times
 * for BS1's icbi cluster alone (ctr=0x8000, 19 invocations), and 121,487
 * times for its dcbi cluster. This recognizer closes the whole loop (or as
 * much of it as the cycle quantum allows) in one interpreter call: identical
 * final GPR/CTR, identical cycle charge (per-iteration cost taken straight
 * from dr_ppc_num_cycles(), summed exactly -- never re-derived or estimated),
 * and identical cache-invalidation side effects. gcn_native_code_invalidate
 * and gcn_title_module_icbi already expose a RANGE api that is a monotonic
 * set-union over pages/chunks (native_code.c's bitmap only counts a page
 * once no matter how many overlapping calls set it; aot_module.c's
 * gcn_aot_module_invalidate unions overlapping chunks the same way) -- so
 * one call over [start, start+32*K) invalidates exactly the set N per-line
 * calls would have.
 *
 * Recognized ONLY on the DECODED INSTRUCTION SHAPE (cache-op class + a
 * self-incrementing addi-by-32 on the cache-op's index register + a
 * bdnz-always branch back to the cache-op), never on PC -- any future title
 * that hits the same idiom at a different address is covered automatically.
 *
 * Exactness / safety gates (fall through to the ordinary one-instruction
 * path -- byte-identical to before this existed -- the instant any of these
 * doesn't hold):
 *   - gcn_interpreter_set_cache_loop_batch_enabled(false): dispatch.c calls
 *     this with GCN_COSIM's enabled state each block (cosim grants exactly
 *     one retired instruction per budget and would desync if a whole loop
 *     retired at once). interpreter.c has no debug_server.c dependency of
 *     its own -- gcn_runtime_core stays link-complete without the TCP/device
 *     sources gcn_boot adds -- so the caller pushes the decision down instead
 *     of this file pulling debug_server.c in;
 *   - never while MSR[EE] is set: both external (pi.c) and decrementer
 *     (cpu_glue.c) delivery gate on MSR[EE], so with EE clear neither check
 *     could have fired at ANY of the per-block boundaries this batch skips,
 *     batched or not -- there is nothing to miss;
 *   - never past cpu->cycle_deadline: the same quantum discipline as the
 *     generated-code taken-backward-branch peephole (dispatch.c's deadline
 *     yield). A real deadline expiry still yields back to dispatch.c's
 *     per-block device tick / interrupt check exactly where the unbatched
 *     path would have -- we just don't pay 3*(iterations before the
 *     deadline) separate round trips to discover that.
 */
static bool s_cache_loop_batch_enabled = true;

/* dispatch.c calls this once per block with !gcn_debug_server_cosim_enabled()
 * (production); tests call it directly to run the same synthetic loop both
 * batched and unbatched and diff the resulting GPR/CTR/cycles/invalidation
 * state for exactness. Defaults to enabled. */
void gcn_interpreter_set_cache_loop_batch_enabled(bool enabled) {
    s_cache_loop_batch_enabled = enabled;
}

static bool try_batch_cache_loop(CPUState* cpu, const PPCInst* in, u32 cia) {
    if (!s_cache_loop_batch_enabled)
        return false;
    switch (in->op) {
    case PPC_OP_ICBI: case PPC_OP_DCBI: case PPC_OP_DCBF:
    case PPC_OP_DCBST: case PPC_OP_DCBTST: case PPC_OP_DCBT:
        break;
    default:
        return false;
    }
    if (cpu->exception)
        return false;
    if (cpu->msr & 0x00008000u)          /* MSR[EE] (PPC bit 16) */
        return false;

    u32 raw2;
    if(!peek_instruction(cpu,cia+4u,&raw2))return false;
    PPCInst in2 = ppc_decode(raw2, cia + 4u);
    if (in2.op != PPC_OP_ADDI)
        return false;
    if (in2.rD != in2.rA || in2.rD != in->rB)   /* addi rX,rX,32; rX == cache-op's index reg */
        return false;
    if ((s32)in2.simm != 32)
        return false;
    if (in->rA != 0u && in->rA == in->rB)       /* base register must stay constant */
        return false;

    u32 raw3;
    if(!peek_instruction(cpu,cia+8u,&raw3))return false;
    PPCInst in3 = ppc_decode(raw3, cia + 8u);
    if (in3.op != PPC_OP_BC)
        return false;
    if (in3.bo != 0x10u || in3.lk)              /* bdnz, ignore CR, always, no link */
        return false;
    if (in3.branch_target != cia)               /* must close back onto the cache-op */
        return false;

    const u32 idx_reg = in->rB;
    const u32 ctr = cpu->ctr;
    const u64 iters_to_exit = ctr == 0u ? 0x100000000ULL : (u64)ctr;

    const u64 per_iter = (u64)dr_ppc_num_cycles(in->op) +
                          (u64)dr_ppc_num_cycles(PPC_OP_ADDI) +
                          (u64)dr_ppc_num_cycles(PPC_OP_BC);
    const u64 budget_cycles = cpu->cycle_deadline > cpu->cycles ?
                               cpu->cycle_deadline - cpu->cycles : 0u;
    const u64 budget_iters = budget_cycles / per_iter;
    const u64 k = iters_to_exit < budget_iters ? iters_to_exit : budget_iters;
    if (k == 0u)
        return false;   /* not even one full iteration fits the remaining
                          * quantum -- let the ordinary single-instruction
                          * path run this one, identical to unbatched. */

    if (in->op == PPC_OP_ICBI) {
        const u32 base_ea = in->rA ? cpu->gpr[in->rA] : 0u;
        const u32 start_addr = base_ea + cpu->gpr[idx_reg];
        const u32 range = (u32)(k * 32ull);
        gcn_native_code_invalidate(start_addr & ~31u, range);
        gcn_title_module_icbi(start_addr & ~31u, range);
        gcn_overlay_icbi(start_addr & ~31u, range);
    }
    /* dcbi/dcbf/dcbst/dcbtst/dcbt are architectural hints with no modeled
     * side effect in this interpreter (see the no-op case in
     * execute_integer's ICBI/DCB* switch) -- nothing else to replay. */

    cpu->gpr[idx_reg] += (u32)(k * 32ull);
    cpu->ctr = (u32)(ctr - (u32)k);
    cpu->cycles += per_iter * k;
    cpu->pc = (k == iters_to_exit) ? cia + 12u /* branch falls through */
                                    : cia;      /* deadline hit mid-loop */

    /* One retired *step*, not 3*k instructions: the batched iterations never
     * call gcn_interpreter_step, so this total legitimately reads lower than
     * an unbatched run over the same guest execution -- expected, not a bug
     * (see the M2 census comparison in the task notes). */
    s_instruction_count++;
    note_edge(cia, cpu->pc, cpu->cycles);
    return true;
}

int gcn_interpreter_step(CPUState* cpu) {
    const u32 cia = cpu->pc;
    u32 raw;
    if(!peek_instruction(cpu,cia,&raw)) {
        fprintf(stderr,"[interpreter] instruction fetch is unaligned or unbacked pc=%08X\n",cia);
        cpu->halted=true;cpu->halt_reason=GCN_HALT_EXCEPTION;
        return 0; /* Deliberate loud-stop floor, not a fabricated data DSI. */
    }
    PPCInst in = ppc_decode(raw, cia);
    if (try_batch_cache_loop(cpu, &in, cia))
        return 1;
    if (!dr_ppc_interpret_decoded(cpu,&in)) {
        fprintf(stderr,"[interpreter] semantic implementation missing pc=%08X raw=%08X\n",cia,raw);
        cpu->halted=true;
        cpu->halt_reason=GCN_HALT_INTERPRETER_UNSUPPORTED;
        return 0;
    }
    s_instruction_count++;
    note_edge(cia, cpu->pc, cpu->cycles);
    return 1;
}

void gcn_interpreter_shutdown(void) {
    if (s_journal) {
        fprintf(s_journal,
                "{\"version\":1,\"event\":\"summary\",\"instructions\":%llu,"
                "\"unique_misses\":%llu,\"unique_edges\":%llu}\n",
                (unsigned long long)s_instruction_count,
                (unsigned long long)s_unique_miss_count,
                (unsigned long long)s_edge_count);
        fclose(s_journal);
        s_journal = NULL;
    }
    if (s_instruction_count || s_unique_miss_count) {
        fprintf(stderr,
                "[interpreter] summary instructions=%llu unique-misses=%llu unique-edges=%llu\n",
                (unsigned long long)s_instruction_count,
                (unsigned long long)s_unique_miss_count,
                (unsigned long long)s_edge_count);
    }
}

u64 gcn_interpreter_instruction_count(void) { return s_instruction_count; }
u64 gcn_interpreter_unique_miss_count(void) { return s_unique_miss_count; }
