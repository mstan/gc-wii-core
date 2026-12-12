// SPDX-License-Identifier: MIT
#undef NDEBUG
#include "../native/gx/render_path.hpp"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>
using namespace gcnllr::render_path;

static_assert(host_refusal(GCN_FALLBACK_DST_ALPHA));
static_assert(!host_refusal(GCN_FALLBACK_READY) && !host_refusal(GCN_FALLBACK_LOGIC) &&
              !host_refusal(GCN_FALLBACK_NO_SCOPE) && !host_refusal(GCN_FALLBACK_CAPACITY));
static_assert(has_choice(true, GCN_FALLBACK_READY));
static_assert(!has_choice(false, GCN_FALLBACK_READY) && !has_choice(true, GCN_FALLBACK_DST_ALPHA));
static_assert(drawn_path(true, true) == GCNLLR_RENDER_PATH_GENERAL);
static_assert(drawn_path(true, false) == GCNLLR_RENDER_PATH_GENERAL);
static_assert(drawn_path(false, true) == GCNLLR_RENDER_PATH_SPECIALIZED);
static_assert(drawn_path(false, false) == GCNLLR_RENDER_PATH_SKIPPED);

namespace {
// A hook's user data. Each decide function only accepts its own tag, so a
// torn {decide,user} pair is detected; `alive` is cleared once the publish
// that replaced the hook returns, so a late call is detected.
struct User {
    int tag;
    std::atomic<bool> alive{true};
    std::atomic<uint64_t> calls{0};
};
std::atomic<uint64_t> violations{0};
template<int Tag> int decide_tagged(void* user, const GcnllrRenderPathDraw*) {
    auto* u = static_cast<User*>(user);
    if (u->tag != Tag || !u->alive.load()) violations.fetch_add(1);
    u->calls.fetch_add(1, std::memory_order_relaxed);
    // Stay inside the lease a little, as a draw does.
    for (int i = 0; i < 64; ++i) std::atomic_signal_fence(std::memory_order_seq_cst);
    if (!u->alive.load()) violations.fetch_add(1);
    return 1;
}
GcnllrRenderPathHook make(int (*decide)(void*, const GcnllrRenderPathDraw*), void* user,
                          void (*drawn)(void*, const GcnllrRenderPathDraw*) = nullptr) {
    return {GCNLLR_RENDER_PATH_ABI, sizeof(GcnllrRenderPathHook), decide, drawn, user};
}

void basic_publish() {
    Slot slot;
    assert(!slot.acquire());
    User user{0};
    auto hook = make(decide_tagged<0>, &user);
    // Invalid hooks change nothing.
    auto bad = hook;
    bad.abi = GCNLLR_RENDER_PATH_ABI + 1;
    assert(!slot.publish(&bad) && !slot.installed());
    bad = hook;
    bad.decide = nullptr;
    assert(!slot.publish(&bad) && !slot.installed());
    bad = hook;
    bad.size = sizeof(GcnllrRenderPathHook) - 1;
    assert(!slot.publish(&bad) && !slot.installed());
    assert(slot.publish(&hook) && slot.installed());
    // The slot keeps its own copy: the caller's struct may go away.
    hook.user = nullptr;
    {
        auto lease = slot.acquire();
        assert(lease && lease->user == &user);
        // Re-entrant publish (from inside decide/drawn) is refused, not deadlocked.
        assert(Slot::reentrant());
        assert(!slot.publish(nullptr) && slot.installed());
    }
    assert(!Slot::reentrant());
    assert(slot.publish(nullptr) && !slot.installed() && !slot.acquire());
}

// Readers acquire continuously while the owner replaces and clears hooks.
void concurrent_publish() {
    Slot slot;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> leases{0};
    std::vector<std::thread> readers;
    for (int t = 0; t < 3; ++t)
        readers.emplace_back([&] {
            GcnllrRenderPathDraw draw{};
            while (!stop.load(std::memory_order_relaxed)) {
                const auto lease = slot.acquire();
                if (!lease) continue;
                lease->decide(lease->user, &draw);
                leases.fetch_add(1, std::memory_order_relaxed);
            }
        });
    std::vector<std::unique_ptr<User>> users;
    User* previous = nullptr;
    for (int i = 0; i < 4000; ++i) {
        // Alternate tags and clears so a torn pair or a stale call shows.
        GcnllrRenderPathHook hook{};
        const GcnllrRenderPathHook* next = nullptr;
        User* user = nullptr;
        if (i % 5 != 4) {
            users.push_back(std::make_unique<User>());
            user = users.back().get();
            user->tag = i & 1;
            hook = make((i & 1) ? decide_tagged<1> : decide_tagged<0>, user);
            next = &hook;
        }
        assert(slot.publish(next));
        // Publish returned: the replaced hook is never called again.
        if (previous) previous->alive.store(false);
        previous = user;
        if (i % 512 == 0) std::this_thread::yield();
    }
    assert(slot.publish(nullptr));
    if (previous) previous->alive.store(false);
    // Readers keep running against the cleared slot for a moment.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    stop.store(true);
    for (auto& reader : readers) reader.join();
    assert(violations.load() == 0);
    std::printf("render path: %llu leases across 4000 publishes, 0 stale or torn calls\n",
                static_cast<unsigned long long>(leases.load()));
}

// The draw site's decision, driven with a recording hook.
struct Recorder {
    int answer = 1;  // decide's return
    std::vector<GcnllrRenderPathDraw> decided, drawn;
};
int record_decide(void* user, const GcnllrRenderPathDraw* draw) {
    auto* r = static_cast<Recorder*>(user);
    r->decided.push_back(*draw);
    return r->answer;
}
void record_drawn(void* user, const GcnllrRenderPathDraw* draw) {
    static_cast<Recorder*>(user)->drawn.push_back(*draw);
}

// Mirrors aurora_retail.py: the general path is tried when it can draw and the
// decision (or readiness) did not select the specialized pipeline; `prepares`
// is whether machine_general_prepare accepts it, else `refusal` is its reason.
bool site(Slot& slot, uint64_t pipeline, bool specialized, bool ready, uint32_t refusal, bool prepares,
          uint32_t prepare_refusal = GCN_FALLBACK_CAPACITY) {
    const auto lease = slot.acquire();
    const bool fallback = refusal == GCN_FALLBACK_READY;
    Draw draw(lease, pipeline, specialized, ready && specialized, refusal);
    bool general = false;
    if (fallback && (!specialized || !draw.use_specialized())) {
        if (prepares) general = true;
        else draw.general_refused(prepare_refusal);
    }
    draw.finish(general);
    return general;
}

void draw_decisions() {
    Slot slot;
    // Without a hook readiness decides and nothing is called.
    assert(site(slot, 7, true, false, GCN_FALLBACK_READY, true));
    assert(!site(slot, 7, true, true, GCN_FALLBACK_READY, true));
    assert(!site(slot, 7, true, false, GCN_FALLBACK_DST_ALPHA, true));

    Recorder rec;
    const auto hook = make(record_decide, &rec, record_drawn);
    assert(slot.publish(&hook));

    // A ready pipeline the session sends to the general path.
    rec.answer = 0;
    assert(site(slot, 7, true, true, GCN_FALLBACK_READY, true));
    // A compiling pipeline the session selects: specialized (the site waits).
    rec.answer = 1;
    assert(!site(slot, 8, true, false, GCN_FALLBACK_READY, true));
    // The general path cannot draw this material on this host: the hook still
    // sees the draw, has no choice, and learns the host reason.
    rec.answer = 0;
    assert(!site(slot, 9, true, false, GCN_FALLBACK_DST_ALPHA, true));
    // A guest-state refusal: no choice, not a host reason.
    assert(!site(slot, 10, true, true, GCN_FALLBACK_LOGIC, true));
    // Requested general, refused for capacity: the specialized pipeline draws.
    assert(!site(slot, 11, true, false, GCN_FALLBACK_READY, false));
    // A general-only material: general, or skipped when the general path refuses.
    assert(site(slot, 0, false, false, GCN_FALLBACK_READY, true));
    assert(!site(slot, 0, false, false, GCN_FALLBACK_READY, false, GCN_FALLBACK_PLAN));

    assert(rec.decided.size() == 7 && rec.drawn.size() == 7);
    const auto& d = rec.drawn;
    assert(d[0].pipeline == 7 && d[0].choice && d[0].ready && d[0].requested == GCNLLR_RENDER_PATH_GENERAL &&
           d[0].drawn == GCNLLR_RENDER_PATH_GENERAL && d[0].refusal == GCN_FALLBACK_READY);
    assert(d[1].choice && !d[1].ready && d[1].requested == GCNLLR_RENDER_PATH_SPECIALIZED &&
           d[1].drawn == GCNLLR_RENDER_PATH_SPECIALIZED);
    assert(!rec.decided[2].choice && rec.decided[2].host_refusal && rec.decided[2].refusal == GCN_FALLBACK_DST_ALPHA);
    assert(d[2].requested == GCNLLR_RENDER_PATH_SPECIALIZED && d[2].drawn == GCNLLR_RENDER_PATH_SPECIALIZED);
    assert(!d[3].choice && !d[3].host_refusal && d[3].drawn == GCNLLR_RENDER_PATH_SPECIALIZED);
    // Requested and drawn differ, with the reason: what a recording must keep.
    assert(rec.decided[4].refusal == GCN_FALLBACK_READY);
    assert(d[4].requested == GCNLLR_RENDER_PATH_GENERAL && d[4].drawn == GCNLLR_RENDER_PATH_SPECIALIZED &&
           d[4].refusal == GCN_FALLBACK_CAPACITY && !d[4].host_refusal);
    assert(d[5].pipeline == 0 && !d[5].specialized && !d[5].choice && d[5].drawn == GCNLLR_RENDER_PATH_GENERAL);
    assert(d[6].requested == GCNLLR_RENDER_PATH_GENERAL && d[6].drawn == GCNLLR_RENDER_PATH_SKIPPED &&
           d[6].refusal == GCN_FALLBACK_PLAN);
    // Pipelines are reported only for specialized materials.
    assert(slot.publish(nullptr));
    const size_t before = rec.decided.size();
    assert(!site(slot, 12, true, true, GCN_FALLBACK_READY, true));
    assert(rec.decided.size() == before);
}
}

int main() {
    basic_publish();
    draw_decisions();
    concurrent_publish();
    std::puts("render path: ok");
    return 0;
}
