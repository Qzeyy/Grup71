/* worker.h - Üretici ve tüketici iş parçacıklarının ortak veri yapısı. */
#ifndef WORKER_H
#define WORKER_H

#include "buffer.h"

#include <pthread.h>
#include <stdatomic.h>

typedef struct {
    pthread_t thread;
    BufferUser user;       /* İsim ve bekleme ölçümleri */
    Buffer *input;         /* Üreticide NULL */
    Buffer *output;        /* Yalnızca tüketen iş parçacığında NULL */
    int interval_ms;       /* Üretim aralığı veya tüketim süresi */
    atomic_int *next_item; /* Tüm üreticilerin paylaştığı öğe sayacı */
    atomic_bool *stop;     /* Program kapanırken true olur */
    long produced;
    long consumed;
} Worker;

#endif
