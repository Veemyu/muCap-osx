#ifndef TINYREC_METRICS_H
#define TINYREC_METRICS_H

#include <stddef.h>
#include <stdint.h>

uint64_t tr_now_ns(void);
uint64_t tr_ticks_to_ns(uint64_t ticks);
int tr_wait_until_ns(uint64_t deadline);
int tr_watchdog_start(unsigned seconds);
int tr_parse_uint(const char *text, unsigned minimum, unsigned maximum,
                  unsigned *value);
double tr_percentile(const double *samples, size_t count, unsigned percent);
void tr_report(const char *stage, const double *milliseconds, size_t count,
               uint64_t elapsed_ns);

#endif
