#pragma once
#include <algorithm>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

namespace inst {
// Catalog indices stay stable for the entire session. The active item is never
// part of the editable pending deque.
class InstallQueue {
public:
    enum class State { Available, Pending, Active, Completed, Failed };
private:
    mutable std::mutex mutex;
    std::deque<size_t> pending;
    std::vector<size_t> completed;
    std::vector<size_t> failed;
    std::optional<size_t> active;
    size_t catalogSize = 0;
    std::vector<State> states;
public:
    State state(size_t id) const {
        std::lock_guard<std::mutex> lock(mutex);
        return id < states.size() ? states[id] : State::Available;
    }
    void reset(size_t count, const std::vector<size_t>& selected) {
        std::lock_guard<std::mutex> lock(mutex);
        catalogSize = count; pending.clear(); completed.clear(); failed.clear(); active.reset();
        states.assign(count, State::Available);
        for (auto id : selected)
            if (id < count && states[id] == State::Available) { pending.push_back(id); states[id] = State::Pending; }
    }
    bool add(size_t id) {
        std::lock_guard<std::mutex> lock(mutex);
        if (id >= catalogSize || (states[id] != State::Available && states[id] != State::Failed)) return false;
        failed.erase(std::remove(failed.begin(), failed.end(), id), failed.end());
        pending.push_back(id); states[id] = State::Pending; return true;
    }
    bool remove(size_t id) {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = std::find(pending.begin(), pending.end(), id);
        if (it == pending.end()) return false;
        pending.erase(it); states[id] = State::Available; return true;
    }
    // Towards the front for a negative offset. Stops at the ends.
    bool move(size_t id, int offset) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = std::find(pending.begin(), pending.end(), id);
        if (it == pending.end()) return false;
        const auto from = it - pending.begin();
        const auto to = std::clamp<std::ptrdiff_t>(from + offset, 0, static_cast<std::ptrdiff_t>(pending.size()) - 1);
        if (from == to) return false;
        pending.erase(it); pending.insert(pending.begin() + to, id); return true;
    }
    std::optional<size_t> next() {
        std::lock_guard<std::mutex> lock(mutex);
        if (active || pending.empty()) return {};
        active = pending.front(); pending.pop_front(); states[*active] = State::Active; return active;
    }
    void finish() {
        std::lock_guard<std::mutex> lock(mutex);
        if (active) { completed.push_back(*active); states[*active] = State::Completed; }
        active.reset();
    }
    // Ends the active item without success. It can be added again.
    void fail() {
        std::lock_guard<std::mutex> lock(mutex);
        if (active) { failed.push_back(*active); states[*active] = State::Failed; }
        active.reset();
    }
    void forgetFailures() {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto id : failed) states[id] = State::Available;
        failed.clear();
    }
    std::vector<size_t> failures() const {
        std::lock_guard<std::mutex> lock(mutex);
        return failed;
    }
    // Everything that still has to be installed, the active item first.
    std::vector<size_t> unfinished() const {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<size_t> ids;
        if (active) ids.push_back(*active);
        ids.insert(ids.end(), pending.begin(), pending.end());
        ids.insert(ids.end(), failed.begin(), failed.end());
        return ids;
    }
    std::vector<size_t> snapshot() const {
        std::lock_guard<std::mutex> lock(mutex);
        return {pending.begin(), pending.end()};
    }
    size_t completedCount() const {
        std::lock_guard<std::mutex> lock(mutex);
        return completed.size();
    }
};
}
