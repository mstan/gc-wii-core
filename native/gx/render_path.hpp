// SPDX-License-Identifier: MIT
#pragma once
// Session renderer path (public ABI: include/gcnllr/native_render_path.h;
// consumer: gcnllr session_replay). Device-free; tested by
// tests/test_render_path.cpp.
//
// The installed hook is immutable and published through an atomic pointer.
// The FIFO translation thread holds a Lease for one draw's whole decision
// (decide, the draw, drawn), so both calls see the same hook. publish()
// replaces it and returns only once no lease on the previous hook remains:
// a cleared hook is never called after the clear returns, and its user data
// may be released. gx.cpp also completes the queued FIFO work first, so the
// change lands at a guest command-stream position.
#include <gcnllr/hitch_ring.h>
#include <gcnllr/native_render_path.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace gcnllr::render_path {
// Whether a general-path refusal reason follows from a host capability rather
// than guest state. Keep in step with retail_general_reason and the render
// profile: GCN_FALLBACK_DST_ALPHA is returned only without dual-source blending.
constexpr bool host_refusal(uint32_t reason) noexcept { return reason == GCN_FALLBACK_DST_ALPHA; }

// The hook's choice applies only to a material with a specialized pipeline
// that the general path can draw here.
constexpr bool has_choice(bool specialized, uint32_t refusal) noexcept {
    return specialized && refusal == GCN_FALLBACK_READY;
}

constexpr uint8_t drawn_path(bool general_drawn, bool specialized) noexcept {
    return uint8_t(general_drawn ? GCNLLR_RENDER_PATH_GENERAL
                   : specialized ? GCNLLR_RENDER_PATH_SPECIALIZED
                                 : GCNLLR_RENDER_PATH_SKIPPED);
}

class Slot {
public:
    using Hook = GcnllrRenderPathHook;

    class Lease {
    public:
        Lease() = default;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        Lease(Lease&& other) noexcept : hook_(other.hook_), slot_(other.slot_), parity_(other.parity_) {
            other.slot_ = nullptr;
            other.hook_ = nullptr;
        }
        ~Lease() { release(); }
        explicit operator bool() const noexcept { return hook_ != nullptr; }
        const Hook* operator->() const noexcept { return hook_; }
        const Hook& operator*() const noexcept { return *hook_; }
        void release() noexcept {
            if (!slot_) return;
            slot_->readers_[parity_].fetch_sub(1, std::memory_order_release);
            --held();
            slot_ = nullptr;
            hook_ = nullptr;
        }

    private:
        friend class Slot;
        const Hook* hook_{};
        Slot* slot_{};
        uint32_t parity_{};
    };

    Slot() = default;
    Slot(const Slot&) = delete;
    Slot& operator=(const Slot&) = delete;

    // Translation thread, once per draw. Empty without a hook. No allocation;
    // without a hook, one relaxed load.
    Lease acquire() noexcept {
        Lease lease;
        if (!hook_.load(std::memory_order_relaxed)) return lease;
        // seq_cst throughout: a publisher that stores the new hook and then
        // finds this parity's count at zero cannot miss a reader that goes
        // on to load the old hook.
        const uint32_t parity = epoch_.load() & 1u;
        readers_[parity].fetch_add(1);
        const Hook* hook = hook_.load();
        if (!hook) {
            readers_[parity].fetch_sub(1, std::memory_order_release);
            return lease;
        }
        ++held();
        lease.hook_ = hook;
        lease.slot_ = this;
        lease.parity_ = parity;
        return lease;
    }

    // Installs a copy of *hook, or clears with nullptr. Returns false, and
    // changes nothing, for an invalid hook or a call made while this thread
    // holds a lease (from inside decide/drawn), which could never complete.
    // On return no lease on the previous hook remains.
    bool publish(const Hook* hook) {
        if (reentrant() || (hook && !valid(*hook))) return false;
        std::unique_ptr<const Hook> next = hook ? std::make_unique<const Hook>(*hook) : nullptr;
        std::lock_guard guard{writer_};
        hook_.store(next.get());
        // Two parity flips, each followed by a wait for the parity left:
        // the first drains readers counted before the flip; the second
        // drains a reader that read the old parity, then stalled past the
        // first wait before counting itself. Readers arriving later count
        // in the new parity and load the new hook. Bounded by the readers
        // that were already in acquire().
        for (int pass = 0; pass < 2; ++pass) {
            const uint32_t left = epoch_.load() & 1u;
            epoch_.store(left ^ 1u);
            while (readers_[left].load() != 0) std::this_thread::yield();
        }
        owned_ = std::move(next);
        return true;
    }

    // This thread holds a lease: it is inside decide/drawn.
    static bool reentrant() noexcept { return held() != 0; }
    static bool valid(const Hook& hook) noexcept {
        return hook.abi == GCNLLR_RENDER_PATH_ABI && hook.size >= sizeof(Hook) && hook.decide;
    }

    bool installed() const noexcept { return hook_.load(std::memory_order_acquire) != nullptr; }

private:
    static uint32_t& held() noexcept {
        static thread_local uint32_t count = 0;
        return count;
    }
    std::atomic<const Hook*> hook_{nullptr};
    std::atomic<uint32_t> epoch_{0};
    std::atomic<uint32_t> readers_[2]{};
    std::mutex writer_;
    std::unique_ptr<const Hook> owned_;
};

// One retail draw's path decision at the draw site (aurora_retail.py):
// constructed once the general path's refusal and the specialized pipeline
// are known, finished once the path is final. Without a lease, readiness
// decides and no hook is called.
class Draw {
public:
    // refusal: why the general path cannot draw (GCN_FALLBACK_READY: it can).
    // ready: the specialized pipeline has compiled.
    Draw(const Slot::Lease& lease, uint64_t pipeline, bool specialized, bool ready, uint32_t refusal)
        : lease_(lease), specialized_(specialized) {
        const bool fallback = refusal == GCN_FALLBACK_READY;
        use_specialized_ = specialized && (!fallback || ready);
        if (!lease_) return;
        info_.pipeline = specialized ? pipeline : 0u;
        info_.refusal = refusal;
        info_.host_refusal = host_refusal(refusal);
        info_.specialized = specialized;
        info_.ready = ready;
        info_.choice = has_choice(specialized, refusal);
        const bool decided = lease_->decide(lease_->user, &info_) != 0;
        if (info_.choice) use_specialized_ = decided;
        info_.requested = uint8_t(use_specialized_ ? GCNLLR_RENDER_PATH_SPECIALIZED : GCNLLR_RENDER_PATH_GENERAL);
    }
    Draw(const Draw&) = delete;
    Draw& operator=(const Draw&) = delete;
    // The path decided: false requests the general path (when it can draw).
    bool use_specialized() const noexcept { return use_specialized_; }
    // The requested general path refused the draw for this reason.
    void general_refused(uint32_t reason) noexcept {
        info_.refusal = reason;
        info_.host_refusal = host_refusal(reason);
    }
    // The path is final: report what actually draws.
    void finish(bool general_drawn) noexcept {
        if (!lease_ || !lease_->drawn) return;
        info_.drawn = drawn_path(general_drawn, specialized_);
        lease_->drawn(lease_->user, &info_);
    }
    const GcnllrRenderPathDraw& info() const noexcept { return info_; }

private:
    const Slot::Lease& lease_;
    GcnllrRenderPathDraw info_{};
    bool specialized_;
    bool use_specialized_;
};

// Defined with the pipeline cache (adapt_render_path.cmake).
extern Slot slot;
// Every pipeline compiled now, in no particular order.
std::vector<uint64_t> ready_pipelines();
}
