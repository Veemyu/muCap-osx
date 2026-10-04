#ifndef MUCAP_DIAGNOSTIC_CSV_H
#define MUCAP_DIAGNOSTIC_CSV_H

#include <pthread.h>
#include <stddef.h>

#define TR_CSV_BYTES 4096
#define TR_CSV_SLOTS 8

typedef struct {
    char data[TR_CSV_BYTES];
    size_t used;
} tr_csv_line;

typedef struct {
    char rows[TR_CSV_SLOTS][TR_CSV_BYTES];
    size_t lengths[TR_CSV_SLOTS];
    unsigned read, count, finished, failed;
    pthread_mutex_t mutex;
    pthread_cond_t ready;
    pthread_t thread;
} tr_csv_writer;

int tr_csv_open(tr_csv_writer *writer);
int tr_csv_append(tr_csv_line *line, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
int tr_csv_publish(tr_csv_writer *writer, const tr_csv_line *line);
int tr_csv_close(tr_csv_writer *writer);

#endif
