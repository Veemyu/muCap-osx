#include "metrics.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>

static void *clock_worker(void *unused)
{
    unsigned i;
    uint64_t previous = tr_now_ns();
    (void)unused;
    for (i = 0; i < 1000; ++i) {
        uint64_t now = tr_now_ns();
        assert(now >= previous);
        previous = now;
    }
    return NULL;
}

int main(void)
{
    double samples[] = {4, 1, 3, 2};
    unsigned number = 0;
    uint64_t before;
    pthread_t workers[4];
    unsigned i;
    for (i = 0; i < 4; ++i)
        assert(!pthread_create(&workers[i], NULL, clock_worker, NULL));
    for (i = 0; i < 4; ++i)
        assert(!pthread_join(workers[i], NULL));
    before = tr_now_ns();
    assert(!tr_parse_uint("30", 1, 120, &number) && number == 30);
    assert(tr_parse_uint("-1", 1, 120, &number));
    assert(tr_parse_uint("+1", 1, 120, &number));
    assert(tr_parse_uint(" 1", 1, 120, &number));
    assert(tr_parse_uint("1x", 1, 120, &number));
    assert(tr_parse_uint("0", 1, 120, &number));
    assert(tr_parse_uint("121", 1, 120, &number));
    assert(tr_parse_uint("999999999999999999999999", 1, 120, &number));
    assert(tr_percentile(samples, 4, 50) == 2);
    assert(tr_percentile(samples, 4, 95) == 4);
    assert(samples[0] == 4 && samples[1] == 1);
    assert(!tr_wait_until_ns(before + 1000000));
    assert(tr_now_ns() >= before + 1000000);
    puts("metrics: OK");
    return 0;
}
