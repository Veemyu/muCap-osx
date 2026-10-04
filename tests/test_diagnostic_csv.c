#include "diagnostic_csv.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    tr_csv_writer writer;
    tr_csv_line line = {{0}, 0};
    FILE *output = tmpfile();
    int saved = dup(STDOUT_FILENO);
    unsigned i;
    char actual[64], expected[64], oversized[TR_CSV_BYTES + 1];
    assert(output && saved >= 0);
    assert(!fflush(stdout));
    assert(dup2(fileno(output), STDOUT_FILENO) >= 0);
    assert(!tr_csv_open(&writer));
    for (i = 0; i < 40; ++i) {
        line.used = 0;
        assert(!tr_csv_append(&line, "%u,%u\n", i, i * 7));
        assert(!tr_csv_publish(&writer, &line));
        usleep(1000);
    }
    assert(!tr_csv_close(&writer));
    assert(dup2(saved, STDOUT_FILENO) >= 0);
    close(saved);
    rewind(output);
    for (i = 0; i < 40; ++i) {
        snprintf(expected, sizeof(expected), "%u,%u\n", i, i * 7);
        assert(fgets(actual, sizeof(actual), output));
        assert(!strcmp(actual, expected));
    }
    assert(!fgets(actual, sizeof(actual), output));
    fclose(output);
    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = 0;
    line.used = 0;
    assert(tr_csv_append(&line, "%s", oversized) == -1);
    memset(&writer, 0, sizeof(writer));
    assert(!pthread_mutex_init(&writer.mutex, NULL));
    writer.count = TR_CSV_SLOTS;
    assert(tr_csv_publish(&writer, &line) == -1);
    assert(writer.count == TR_CSV_SLOTS);
    assert(!pthread_mutex_destroy(&writer.mutex));
    puts("diagnostic CSV: ordered writer, bounded rows/queue: OK");
    return 0;
}
