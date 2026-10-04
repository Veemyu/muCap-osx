#include "diagnostic_csv.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check_thread(int status, const char *operation)
{
    if (status) {
        fprintf(stderr, "Diagnostic %s: %s\n", operation, strerror(status));
        exit(EXIT_FAILURE);
    }
}

static void *write_rows(void *opaque)
{
    tr_csv_writer *writer = opaque;
    char row[TR_CSV_BYTES];
    for (;;) {
        size_t bytes;
        check_thread(pthread_mutex_lock(&writer->mutex), "writer lock");
        while (!writer->count && !writer->finished)
            check_thread(pthread_cond_wait(&writer->ready, &writer->mutex), "writer wait");
        if (!writer->count) {
            check_thread(pthread_mutex_unlock(&writer->mutex), "writer unlock");
            break;
        }
        bytes = writer->lengths[writer->read];
        memcpy(row, writer->rows[writer->read], bytes);
        writer->read = (writer->read + 1) % TR_CSV_SLOTS;
        --writer->count;
        check_thread(pthread_mutex_unlock(&writer->mutex), "writer unlock");
        if (fwrite(row, 1, bytes, stdout) != bytes || fflush(stdout)) {
            fprintf(stderr, "Diagnostic output write failed\n");
            check_thread(pthread_mutex_lock(&writer->mutex), "writer failure lock");
            writer->failed = 1;
            check_thread(pthread_mutex_unlock(&writer->mutex), "writer failure unlock");
            break;
        }
    }
    return NULL;
}

int tr_csv_open(tr_csv_writer *writer)
{
    int status;
    memset(writer, 0, sizeof(*writer));
    status = pthread_mutex_init(&writer->mutex, NULL);
    if (status) {
        fprintf(stderr, "Diagnostic mutex init: %s\n", strerror(status));
        return -1;
    }
    status = pthread_cond_init(&writer->ready, NULL);
    if (status) {
        fprintf(stderr, "Diagnostic condition init: %s\n", strerror(status));
        check_thread(pthread_mutex_destroy(&writer->mutex), "mutex cleanup");
        return -1;
    }
    status = pthread_create(&writer->thread, NULL, write_rows, writer);
    if (status) {
        fprintf(stderr, "Diagnostic writer start: %s\n", strerror(status));
        check_thread(pthread_cond_destroy(&writer->ready), "condition cleanup");
        check_thread(pthread_mutex_destroy(&writer->mutex), "mutex cleanup");
        return -1;
    }
    return 0;
}

int tr_csv_append(tr_csv_line *line, const char *format, ...)
{
    va_list arguments;
    int bytes;
    va_start(arguments, format);
    bytes = vsnprintf(line->data + line->used, TR_CSV_BYTES - line->used, format, arguments);
    va_end(arguments);
    if (bytes < 0 || (size_t)bytes >= TR_CSV_BYTES - line->used) {
        fprintf(stderr, "Diagnostic CSV row exceeded its fixed bound\n");
        return -1;
    }
    line->used += bytes;
    return 0;
}

int tr_csv_publish(tr_csv_writer *writer, const tr_csv_line *line)
{
    unsigned slot;
    int failed;
    check_thread(pthread_mutex_lock(&writer->mutex), "publish lock");
    failed = writer->failed || writer->count == TR_CSV_SLOTS;
    if (!failed) {
        slot = (writer->read + writer->count) % TR_CSV_SLOTS;
        memcpy(writer->rows[slot], line->data, line->used);
        writer->lengths[slot] = line->used;
        ++writer->count;
        check_thread(pthread_cond_signal(&writer->ready), "publish wake");
    }
    check_thread(pthread_mutex_unlock(&writer->mutex), "publish unlock");
    if (failed) {
        fprintf(stderr, "Diagnostic output failed or bounded writer queue overran\n");
        return -1;
    }
    return 0;
}

int tr_csv_close(tr_csv_writer *writer)
{
    int failed;
    check_thread(pthread_mutex_lock(&writer->mutex), "finish lock");
    writer->finished = 1;
    check_thread(pthread_cond_signal(&writer->ready), "finish wake");
    check_thread(pthread_mutex_unlock(&writer->mutex), "finish unlock");
    check_thread(pthread_join(writer->thread, NULL), "writer join");
    failed = writer->failed;
    check_thread(pthread_cond_destroy(&writer->ready), "condition destroy");
    check_thread(pthread_mutex_destroy(&writer->mutex), "mutex destroy");
    return failed ? -1 : 0;
}
