#include "pacing.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

int main(void)
{
    uint64_t value, previous = 0, offset, next;
    unsigned frame;
    assert(!tr_pacing_offset_ns(1, 60, 1, &value) && value == 16666666);
    assert(!tr_pacing_offset_ns(60, 60, 1, &value) && value == 1000000000);
    assert(!tr_pacing_offset_ns(1, 74375, 1242, &value) && value == 16699159);
    assert(!tr_pacing_offset_ns(74375, 74375, 1242, &value) &&
           value == UINT64_C(1242000000000));
    for (frame = 1; frame <= 3600; ++frame) {
        assert(!tr_pacing_offset_ns(frame, 74375, 1242, &offset));
        assert(offset > previous);
        assert(!tr_pacing_next_ns(100, 100 + previous + 1, 74375, 1242, &next));
        assert(next == 100 + offset);
        previous = offset;
    }
    assert(!tr_pacing_next_ns(500, 400, 60, 1, &next) && next == 500);
    assert(!tr_pacing_next_ns(500, 500, 60, 1, &next) && next == 500);
    assert(tr_pacing_offset_ns(1, 0, 1, &value) == -1);
    assert(tr_pacing_offset_ns(UINT64_MAX, 1, 1, &value) == -1);
    assert(tr_pacing_next_ns(0, UINT64_MAX, 60, 1, &next) == -1);
    assert(tr_pacing_next_ns(UINT64_MAX - 1, UINT64_MAX, 60, 1, &next) == -1);
    puts("rational pacing: native/integer, late anchors, no accumulated drift, bounds: OK");
    return 0;
}
