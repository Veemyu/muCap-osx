#include "metrics.h"
#include "diagnostic_csv.h"

#include <libproc.h>
#include <errno.h>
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
    uint64_t begin;
    uint64_t previous_pid_ns[16];
    unsigned warned[16] = {0};
    tr_csv_writer writer;
    tr_csv_line line = {{0}, 0};
    int result = 1;
    unsigned skipped = 0;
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
        previous_pid_ns[i] = tr_now_ns();
    }
    if (core_ticks(before, &previous_cores) || tr_watchdog_start(seconds + 10))
        return 1;
    if (tr_csv_open(&writer)) return 1;
#define APPEND(...) do { if (tr_csv_append(&line, __VA_ARGS__)) goto cleanup; } while (0)
    APPEND("elapsed_s,host_time_ns,sample_lateness_ms,sampling_skips");
    for (i = 0; i < previous_cores; ++i)
        APPEND(",core%u_busy_pct", i);
    for (i = 0; i < (unsigned)argc - 2; ++i)
        APPEND(",pid%u_cpu_pct,pid%u_threads,pid%u_running,pid%u_rss_mib",
               pids[i], pids[i], pids[i], pids[i]);
    APPEND("\n");
    if (tr_csv_publish(&writer, &line)) goto cleanup;
    begin = tr_now_ns();
    for (sample = 1; sample <= seconds; ++sample) {
        uint64_t now;
        if (tr_wait_until_ns(begin + (uint64_t)sample * 1000000000) ||
            core_ticks(after, &cores))
            goto cleanup;
        now = tr_now_ns();
        {
            unsigned actual = (unsigned)((now - begin) / 1000000000);
            if (actual > sample) {
                skipped += actual - sample;
                sample = actual;
                fprintf(stderr, "CPU diagnostic sampling deadline missed\n");
            }
        }
        if (cores != previous_cores) {
            fprintf(stderr, "Logical-core topology changed\n");
            goto cleanup;
        }
        line.used = 0;
        APPEND("%.6f,%llu,%.3f,%u", (now - begin) / 1e9, (unsigned long long)now,
               (now - begin - (uint64_t)sample * 1000000000) / 1e6, skipped);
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
            APPEND(",%.3f", total ? (total - idle) * 100.0 / total : 0.0);
        }
        for (i = 0; i < (unsigned)argc - 2; ++i) {
            struct proc_taskinfo current;
            errno = 0;
            if (proc_pidinfo(pids[i], PROC_PIDTASKINFO, 0, &current,
                             sizeof(current)) != sizeof(current)) {
                APPEND(",NA,NA,NA,NA");
                if (!warned[i]) {
                    fprintf(stderr, "PID %u telemetry unavailable: %s\n", pids[i],
                            errno ? strerror(errno) : "short proc_pidinfo result");
                    warned[i] = 1;
                }
            } else {
                uint64_t cpu = current.pti_total_user + current.pti_total_system;
                uint64_t old = previous[i].pti_total_user + previous[i].pti_total_system;
                if (cpu >= old)
                    APPEND(",%.3f", (cpu - old) * 100.0 / (now - previous_pid_ns[i]));
                else {
                    APPEND(",NA");
                    fprintf(stderr, "PID %u CPU counter reset\n", pids[i]);
                }
                APPEND(",%d,%d,%.3f",
                       current.pti_threadnum, current.pti_numrunning,
                       current.pti_resident_size / 1048576.0);
                previous[i] = current;
                previous_pid_ns[i] = now;
                warned[i] = 0;
            }
        }
        APPEND("\n");
        if (tr_csv_publish(&writer, &line)) goto cleanup;
        memcpy(before, after, cores * CPU_STATE_MAX * sizeof(before[0]));
    }
    result = skipped ? 1 : 0;
cleanup:
    if (tr_csv_close(&writer)) result = 1;
    return result;
}
