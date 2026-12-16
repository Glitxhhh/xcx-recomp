#include <assert.h>
#include "headroom_reserve.h"

int main(void) {
    const uint64_t mib = 1ull << 20, block = 256 * mib, reserve = 4096 * mib;
    assert(headroom_action(0, 0, block) == HR_GROW);
    assert(headroom_action(0, reserve, block) == HR_DROP);
    assert(headroom_action(reserve - 1, reserve, block) == HR_DROP);
    assert(headroom_action(reserve, reserve, block) == HR_KEEP);
    assert(headroom_action(reserve + block - 1, reserve, block) == HR_KEEP);
    assert(headroom_action(reserve + block, reserve, block) == HR_GROW);
    assert(headroom_action(UINT64_MAX, UINT64_MAX - 1, block) == HR_KEEP);
    assert(headroom_action(reserve + 16 * mib, reserve, 16 * mib) == HR_GROW);
    // Successive samples cross both thresholds. Dropping a spare cannot prevent a later retry.
    uint64_t samples[] = {reserve + block, reserve + 1, 0, reserve, reserve + 2 * block};
    int actions[] = {HR_GROW, HR_KEEP, HR_DROP, HR_KEEP, HR_GROW};
    for (unsigned i = 0; i < sizeof samples / sizeof *samples; i++)
        assert(headroom_action(samples[i], reserve, block) == actions[i]);
    return 0;
}
