/* monitor.h - Kilitlenme (deadlock) tespit ve kurtarma modülü.
 *
 * İş parçacıkları ne beklediklerini buraya bildirir. Ayrı bir izleyici iş
 * parçacığı bu bilgiden bekleme grafiğini (wait-for graph) kurup tarar. */
#ifndef MONITOR_H
#define MONITOR_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

struct Buffer;

typedef enum {
    STATE_RUNNING,        /* Çalışıyor veya uyuyor */
    STATE_WAIT_LOCK,      /* Tamponun kilidini bekliyor */
    STATE_WAIT_FULL,      /* Tampon dolu, yer açılmasını bekliyor */
    STATE_WAIT_EMPTY      /* Tampon boş, öğe gelmesini bekliyor */
} WaitState;

typedef struct {
    long deadlocks;       /* Tespit edilen kilitlenme sayısı */
    long recovered;       /* Kurban seçilerek çözülenler */
    char last_cycle[512]; /* Son bulunan döngünün metni */
} MonitorStats;

/* buffers dizisi izleyici çalıştığı sürece geçerli kalmalıdır. */
void monitor_init(struct Buffer *buffers, int buffer_count);

/* inputs/outputs: i. bit, i numaralı tamponu tükettiğini/ürettiğini belirtir.
 * İş parçacıkları başlatılmadan önce çağrılır. */
void monitor_add_thread(int id, const char *name, uint32_t inputs, uint32_t outputs);

void monitor_start(const atomic_bool *stop);
void monitor_join(void);
MonitorStats monitor_stats(void);

/* --- İş parçacıklarının durum bildirimleri --- */
void monitor_waiting(int thread, WaitState state, int buffer);
void monitor_running(int thread);                /* Bekleme bitti */
void monitor_acquired(int thread, int buffer);   /* Kilit ALINDIKTAN sonra */
void monitor_released(int buffer);               /* Kilit BIRAKILMADAN önce */

/* Bu iş parçacığı kurban seçildi mi? */
bool monitor_is_victim(int thread);

#endif
