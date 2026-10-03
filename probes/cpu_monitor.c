#include "metrics.h"

#include <libproc.h>
#include <mach/mach.h>
#include <mach/processor_info.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc_info.h>

static int core_ticks(uint64_t *ticks, unsigned *cores)
{
    processor_info_array_t info = NULL;
    mach_msg_type_number_t size = 0;
    natural_t count = 0;
    unsigned i;
    kern_return_t status = host_processor_info(mach_host_self(),
        PROCESSOR_CPU_LOAD_INFO, &count, &info, &size);
    if (status != KERN_SUCCESS || count > 64) {
        fprintf(stderr, "Cannot read logical-core counters: %d\n", status);
        return -1;
    }
    for (i = 0; i < count * CPU_STATE_MAX; ++i)
        ticks[i] = (uint32_t)info[i];
    *cores = count;
    status = vm_deallocate(mach_task_self(), (vm_address_t)info,
                            size * sizeof(integer_t));
    if (status != KERN_SUCCESS) {
        fprintf(stderr, "Cannot release core-counter snapshot: %d\n", status);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    uint64_t before[64 * CPU_STATE_MAX], after[64 * CPU_STATE_MAX];
    struct proc_taskinfo previous[16];
    unsigned pids[16], i, sample, seconds, cores, previous_cores;
    uint64_t begin, last;
    if (argc < 3 || argc > 18 || tr_parse_uint(argv[1], 1, 120, &seconds)) {
        fprintf(stderr, "Usage: cpu-monitor SECONDS PID [PID...]\n");
        return 2;
    }
    memset(previous, 0, sizeof(previous));
    for (i = 0; i < (unsigned)argc - 2; ++i) {
        if (tr_parse_uint(argv[i + 2], 1, 2147483647, &pids[i])) {
            fprintf(stderr, "Invalid process ID\n");
            return 2;
        }
        if (proc_pidinfo(pids[i], PROC_PIDTASKINFO, 0, &previous[i],
                         sizeof(previous[i])) != sizeof(previous[i])) {
            fprintf(stderr, "Cannot inspect requested PID %u\n", pids[i]);
            return 1;
        }
    }
    if (core_ticks(before, &previous_cores) || tr_watchdog_start(seconds + 10))
        return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("elapsed_s");
    for (i = 0; i < previous_cores; ++i)
        printf(",core%u_busy_pct", i);
    for (i = 0; i < (unsigned)argc - 2; ++i)
        printf(",pid%u_cpu_pct,pid%u_threads,pid%u_running,pid%u_rss_mib",
               pids[i], pids[i], pids[i], pids[i]);
    putchar('\n');
    begin = last = tr_now_ns();
    for (sample = 1; sample <= seconds; ++sample) {
        uint64_t now, interval;
        if (tr_wait_until_ns(begin + (uint64_t)sample * 1000000000) ||
            core_ticks(after, &cores))
            return 1;
        now = tr_now_ns();
        interval = now - last;
        if (cores != previous_cores) {
            fprintf(stderr, "Logical-core topology changed\n");
            return 1;
        }
        printf("%.6f", (now - begin) / 1e9);
        for (i = 0; i < cores; ++i) {
            unsigned state;
            uint64_t total = 0, idle = 0;
            for (state = 0; state < CPU_STATE_MAX; ++state) {
                unsigned index = i * CPU_STATE_MAX + state;
                uint64_t delta = (uint32_t)(after[index] - before[index]);
                total += delta;
                if (state == CPU_STATE_IDLE)
                    idle = delta;
            }
            printf(",%.3f", total ? (total - idle) * 100.0 / total : 0.0);
        }
        for (i = 0; i < (unsigned)argc - 2; ++i) {
            struct proc_taskinfo current;
            if (proc_pidinfo(pids[i], PROC_PIDTASKINFO, 0, &current,
                             sizeof(current)) != sizeof(current)) {
                printf(",NA,NA,NA,NA");
            } else {
                uint64_t cpu = current.pti_total_user + current.pti_total_system;
                uint64_t old = previous[i].pti_total_user + previous[i].pti_total_system;
                printf(",%.3f,%d,%d,%.3f", cpu >= old ? (cpu - old) * 100.0 / interval : 0.0,
                       current.pti_threadnum, current.pti_numrunning,
                       current.pti_resident_size / 1048576.0);
                previous[i] = current;
            }
        }
        putchar('\n');
        memcpy(before, after, cores * CPU_STATE_MAX * sizeof(before[0]));
        last = now;
    }
    return 0;
}
