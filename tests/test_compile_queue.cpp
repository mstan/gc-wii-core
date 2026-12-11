// SPDX-License-Identifier: MIT
#include "../native/gx/compile_queue.hpp"
#include "../native/gx/compile_priority.hpp"
#include <cassert>
struct Pending {uint64_t hash;uint32_t hitchPriority;};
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
    gcnllr::compile_thread_priority(true,false);
    gcnllr::compile_thread_priority(false,false);
    gcnllr::compile_thread_priority(false,true);
}
