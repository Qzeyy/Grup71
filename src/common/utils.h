/* utils.h - Zaman, uyku ve hata kontrolü için ortak yardımcılar. */
#ifndef UTILS_H
#define UTILS_H

#include <stdatomic.h>
#include <stdint.h>

/* Monotonik saati nanosaniye olarak döndürür (sistem saati değişse de geri gitmez). */
int64_t now_ns(void);

/* ms milisaniye uyur. sleep() yalnızca saniye kabul ettiği için nanosleep kullanılır.
 * stop bayrağı kalkarsa uyku erken biter; böylece program kapanırken beklemez. */
void sleep_ms(int ms, const atomic_bool *stop);

/* pthread fonksiyonlarının dönüş kodunu denetler; hata varsa programı sonlandırır. */
void check_pthread(int rc, const char *operation);

#endif
