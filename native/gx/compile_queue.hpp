// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <utility>
namespace gcnllr::compile_queue {
// Existing in-flight work has no queue entry. Promoting queued work never
// claims that an already running driver compilation can be preempted.
template<class T,class Key>
T* promote(std::deque<T>& urgent,std::deque<T>& normal,std::deque<T>& background,
           Key key,uint32_t priority) {
    const auto find=[&](auto& queue) {
        return std::find_if(queue.begin(),queue.end(),[&](const auto& item){return item.hash==key;});
    };
    if(auto it=find(urgent);it!=urgent.end())return &*it;
    if(auto it=find(normal);it!=normal.end()) {
        if(priority<2)return &*it;
        urgent.emplace_front(std::move(*it));normal.erase(it);
        urgent.front().hitchPriority=2;return &urgent.front();
    }
    auto it=find(background);if(it==background.end())return nullptr;
    if(priority==0)return &*it;
    if(priority==1) {
        normal.emplace_back(std::move(*it));background.erase(it);
        normal.back().hitchPriority=1;return &normal.back();
    }
    urgent.emplace_front(std::move(*it));background.erase(it);
    urgent.front().hitchPriority=2;return &urgent.front();
}
// Workers share one condition variable but wait on different predicates: the
// reserved worker accepts urgent work only. notify_one may wake just that
// worker for a normal item; it sleeps again and the wake-up is lost.
template<class ConditionVariable>
void wake_workers(ConditionVariable& cv) noexcept {cv.notify_all();}
}
