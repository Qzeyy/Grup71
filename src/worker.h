/* worker.h - Üretici ve tüketici iş parçacıklarının ortak veri yapısı. */
#ifndef WORKER_H
#define WORKER_H

#include "buffer.h"

#include <pthread.h>
#include <stdatomic.h>

typedef struct {
    pthread_t thread;
    BufferUser user;       /* Kimlik ve bekleme ölçümleri */
    Buffer *input[2];      /* Üreticide NULL. İkincisi yalnızca A+B>C1 biçiminde dolu */
    Buffer *output[2];     /* Yalnızca tüketende NULL. İkincisi P1>A+B biçiminde dolu */
    int interval_ms;       /* Üretim aralığı veya tüketim süresi */
    atomic_int *next_item; /* Tüm üreticilerin paylaştığı öğe sayacı */
    long produced;         /* Tamponlara eklediği öğe */
    long consumed;         /* Tamponlardan aldığı öğe */
    long dropped;          /* Kilitlenmeyi çözmek için attığı öğe */
} Worker;

#endif
