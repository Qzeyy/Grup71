/* utils.c - Ortak yardımcı fonksiyonların gerçekleştirimi. */
#include "utils.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Uzun uykular bu büyüklükte parçalara bölünür, her parçada stop bayrağına bakılır. */
#define SLEEP_SLICE_MS 50

int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

void sleep_ms(int ms, const atomic_bool *stop)
{
    while (ms > 0 && !atomic_load(stop)) {
        int slice = ms < SLEEP_SLICE_MS ? ms : SLEEP_SLICE_MS;
        struct timespec left = { 0, slice * 1000000L };

        /* Uyku bir sinyalle bölünürse kalan süre kadar devam et. */
        while (nanosleep(&left, &left) == -1 && errno == EINTR) {
        }
        ms -= slice;
    }
}

void check_pthread(int rc, const char *operation)
{
    if (rc != 0) {
        fprintf(stderr, "HATA: %s: %s\n", operation, strerror(rc));
        exit(EXIT_FAILURE);
    }
}
