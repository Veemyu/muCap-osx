#include "metrics.h"

#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

static mach_timebase_info_data_t timebase;
static pthread_once_t timebase_once = PTHREAD_ONCE_INIT;

static void probe_timeout(int signal_number)
{
    static const char message[] =
        "Probe exceeded its timeout; stopped with status 124. "
        "Any output movie is incomplete.\n";
    (void)signal_number;
    (void)write(STDERR_FILENO, message, sizeof(message) - 1);
    _exit(124);
}

int tr_watchdog_start(unsigned seconds)
{
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = probe_timeout;
    sigemptyset(&action.sa_mask);
    if (!seconds || sigaction(SIGALRM, &action, NULL)) {
        fprintf(stderr, "Cannot install probe timeout\n");
        return -1;
    }
    alarm(seconds);
    return 0;
}

static void read_timebase(void)
{
    if (mach_timebase_info(&timebase) != KERN_SUCCESS ||
        !timebase.denom || !timebase.numer) {
        fprintf(stderr, "Cannot read monotonic timebase\n");
        exit(EXIT_FAILURE);
    }
}

static void init_timebase(void)
{
    int status = pthread_once(&timebase_once, read_timebase);
    if (status) {
        fprintf(stderr, "Cannot initialize monotonic clock: %s\n", strerror(status));
        exit(EXIT_FAILURE);
    }
}

uint64_t tr_now_ns(void)
{
    return tr_ticks_to_ns(mach_absolute_time());
}

uint64_t tr_ticks_to_ns(uint64_t ticks)
{
    init_timebase();
    return ticks / timebase.denom * timebase.numer +
           ticks % timebase.denom * timebase.numer / timebase.denom;
}

int tr_wait_until_ns(uint64_t deadline)
{
    uint64_t ticks;
    kern_return_t status;
    init_timebase();
    ticks = deadline / timebase.numer * timebase.denom +
            (deadline % timebase.numer * timebase.denom + timebase.numer - 1) /
            timebase.numer;
    do {
        status = mach_wait_until(ticks);
    } while (status == KERN_ABORTED);
    if (status != KERN_SUCCESS) {
        fprintf(stderr, "Monotonic wait failed: %d\n", status);
        return -1;
    }
    return 0;
}

int tr_parse_uint(const char *text, unsigned minimum, unsigned maximum,
                  unsigned *value)
{
    char *end;
    unsigned long parsed;
    if (!text || !*text || *text < '0' || *text > '9')
        return -1;
    errno = 0;
    parsed = strtoul(text, &end, 10);
    if (errno || *end || parsed > UINT_MAX ||
        parsed < minimum || parsed > maximum)
        return -1;
    *value = (unsigned)parsed;
    return 0;
}

static int compare_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

double tr_percentile(const double *samples, size_t count, unsigned percent)
{
    double *sorted, result;
    size_t rank;
    if (!count || percent > 100) {
        fprintf(stderr, "Invalid percentile request\n");
        return -1.0;
    }
    sorted = malloc(count * sizeof(*sorted));
    if (!sorted) {
        fprintf(stderr, "Cannot allocate percentile workspace\n");
        return -1.0;
    }
    memcpy(sorted, samples, count * sizeof(*sorted));
    qsort(sorted, count, sizeof(*sorted), compare_double);
    rank = (count / 100) * percent +
           ((count % 100) * percent + 99) / 100;
    result = sorted[rank ? rank - 1 : 0];
    free(sorted);
    return result;
}

void tr_report(const char *stage, const double *milliseconds, size_t count,
               uint64_t elapsed_ns)
{
    double total = 0.0;
    size_t i;
    for (i = 0; i < count; ++i)
        total += milliseconds[i];
    printf("stage=%s samples=%lu mean_ms=%.3f p50_ms=%.3f p95_ms=%.3f "
           "p99_ms=%.3f elapsed_ms=%.3f throughput_fps=%.3f\n",
           stage, (unsigned long)count, count ? total / count : 0.0,
           tr_percentile(milliseconds, count, 50),
           tr_percentile(milliseconds, count, 95),
           tr_percentile(milliseconds, count, 99),
           elapsed_ns / 1e6,
           elapsed_ns ? count * 1e9 / elapsed_ns : 0.0);
}
