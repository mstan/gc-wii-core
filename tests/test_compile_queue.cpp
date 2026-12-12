// SPDX-License-Identifier: MIT
#undef NDEBUG
#include "../native/gx/compile_queue.hpp"
#include "../native/gx/compile_priority.hpp"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
struct Pending {uint64_t hash;uint32_t hitchPriority;};
struct CountingCv {
    int one=0,all=0;
    void notify_one() noexcept {++one;}
    void notify_all() noexcept {++all;}
};
// The pipeline workers' shape: one condition variable, a reserved worker that
// accepts urgent work only, and a general worker. A normal item must reach
// the general worker even when the reserved worker is also waiting.
static void normal_item_reaches_general_worker() {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Pending> urgent,normal;
    bool stop=false;
    int waiting=0;
    uint64_t reservedTook=0,generalTook=0;
    const auto worker=[&](bool urgentOnly,uint64_t& took) {
        std::unique_lock lock(mutex);
        ++waiting;
        const auto ready=[&] {return stop || !urgent.empty() || (!urgentOnly && !normal.empty());};
        if(!cv.wait_for(lock,std::chrono::seconds(10),ready) || stop)return;
        auto& queue=urgent.empty() ? normal : urgent;
        took=queue.front().hash;queue.pop_front();
    };
    std::thread reserved(worker,true,std::ref(reservedTook));
    std::thread general(worker,false,std::ref(generalTook));
    for(;;) {
        {
            // Both counted under the mutex and released it only by waiting.
            std::lock_guard lock(mutex);
            if(waiting==2) {normal.push_back({7,1});break;}
        }
        std::this_thread::yield();
    }
    gcnllr::compile_queue::wake_workers(cv);
    general.join();
    {
        std::lock_guard lock(mutex);
        stop=true;
    }
    cv.notify_all();
    reserved.join();
    assert(generalTook==7 && reservedTook==0 && normal.empty());
}
int main() {
    std::deque<Pending> urgent,normal{{1,1},{2,1}},background{{3,0},{4,0}};
    auto* promoted=gcnllr::compile_queue::promote(urgent,normal,background,2ull,2);
    assert(promoted && promoted->hash==2 && promoted->hitchPriority==2);
    assert(urgent.front().hash==2 && normal.size()==1 && normal.front().hash==1);
    promoted=gcnllr::compile_queue::promote(urgent,normal,background,3ull,1);
    assert(promoted && normal.back().hash==3 && background.size()==1);
    promoted=gcnllr::compile_queue::promote(urgent,normal,background,3ull,2);
    assert(promoted && urgent.front().hash==3 && urgent.back().hash==2);
    assert(gcnllr::compile_queue::promote(urgent,normal,background,3ull,0)==&urgent.front());
    assert(!gcnllr::compile_queue::promote(urgent,normal,background,99ull,2));
    assert(background.front().hash==4);
    // Workers wait on different predicates: every queued item wakes all.
    CountingCv counting;
    gcnllr::compile_queue::wake_workers(counting);
    assert(counting.all==1 && counting.one==0);
    normal_item_reaches_general_worker();
    gcnllr::compile_thread_priority(true,false);
    gcnllr::compile_thread_priority(false,false);
    gcnllr::compile_thread_priority(false,false);
    gcnllr::compile_thread_priority(false,true);
}
