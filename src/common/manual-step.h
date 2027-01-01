#pragma once

#include <atomic>
#include <cstdint>
#include <limits>

// The producer owns all transitions. The managed CLI can read counts even
// when cancellation prevents a final usage event from reaching the client.
struct common_manual_step {
    std::atomic<uint64_t> consumed{0};
    std::atomic<uint64_t> committed{0};
    std::atomic<bool> cancelled{false};

    void begin_turn() {
        consumed = 0;
        committed = 0;
        end();
        operator_paused = uncertainty = false;
        active = true;
    }

    // Return true if a pending step was discarded on this edge.
    bool update_blockers(bool paused, bool uncertain) {
        operator_paused = paused;
        uncertainty = uncertain;
        if (!blocked()) return false;
        const bool discarded = pending;
        disarm();
        return discarded;
    }

    bool paused() const { return operator_paused; }
    bool blocked() const { return operator_paused || uncertainty; }

    uint64_t arm() {
        if (!active || blocked() || cancelled || selecting) return 0;
        if (!ready && sequence != std::numeric_limits<uint64_t>::max()) ready = ++sequence;
        return ready;
    }

    bool offer(uint64_t id) {
        if (!id || id != ready || pending || cancelled) return false;
        pending = true;
        return true;
    }

    bool try_consume() {
        if (!pending || cancelled || blocked()) return false;
        disarm();
        selecting = true;
        ++consumed;
        return true;
    }

    void record_commit(bool eog) {
        if (selecting && !eog) ++committed;
        selecting = false;
        if (eog) end();
    }

    void end() {
        disarm();
        active = selecting = false;
    }

private:
    void disarm() { ready = 0; pending = false; }
    uint64_t sequence = 0;
    uint64_t ready = 0;
    bool pending = false;
    bool active = false;
    bool selecting = false;
    bool operator_paused = false;
    bool uncertainty = false;
};
