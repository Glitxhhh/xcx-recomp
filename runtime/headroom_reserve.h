#pragma once
#include <stdint.h>

// A spare can stay while the reserve is intact. Requiring room for another block just
// to keep it would cause repeated frees and allocations near the threshold.
enum { HR_DROP, HR_KEEP, HR_GROW };

static inline int headroom_action(uint64_t available, uint64_t reserve, uint64_t block) {
    if (!reserve) return HR_GROW;
    if (available < reserve) return HR_DROP;
    return available - reserve < block ? HR_KEEP : HR_GROW;
}
