/* buffer.h - İş parçacıkları arasında paylaşılan sınırlı (dairesel) tampon. */
#ifndef BUFFER_H
#define BUFFER_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int value;
    int64_t added_ns;        /* Tampona eklendiği an (bekleme ölçümü için) */
} Item;

typedef struct Buffer {
    int id;                  /* İzleyicinin kullandığı numara */
    const char *name;
    Item *items;
    int capacity;
    atomic_int count;        /* Öğe sayısı. İzleyici kilitsiz okuduğu için atomik */
    int head;                /* Sıradaki öğenin çıkarılacağı yer */
    int tail;                /* Sıradaki öğenin ekleneceği yer */
    long total_in;           /* Toplam eklenen */
    long total_out;          /* Toplam çıkarılan */
    int64_t queued_ns;       /* Çıkarılan öğelerin tamponda geçirdiği toplam süre */
    atomic_long contention;  /* Kilit kaç kez başkası tarafından tutuluyordu */
    bool closed;             /* Program kapanıyor, artık kimse beklemesin */
    pthread_mutex_t lock;    /* count ve contention dışındaki alanlar yalnızca bu
                              * kilitle okunur; count da yalnızca bu kilitle değişir */
    pthread_cond_t not_full;   /* Üreticiler burada bekler */
    pthread_cond_t not_empty;  /* Tüketiciler burada bekler */
} Buffer;

/* Tamponu kullanan iş parçacığının kimliği ve ölçümleri.
 * Ölçümleri yalnızca sahibi yazar, bu yüzden ayrıca kilit gerekmez. */
typedef struct {
    int id;                  /* İzleyicideki numarası */
    const char *name;
    const atomic_bool *stop;
    long operations;         /* Tamamlanan ekleme/çıkarma işlemi */
    long block_count;        /* Dolu/boş tampon yüzünden kaç kez bekledi */
    int64_t blocked_ns;      /* Bu beklemelerin toplam süresi */
    long lock_wait_count;    /* Kaç kez kilit bekledi */
    int64_t lock_wait_ns;    /* Kilit beklemelerinin toplam süresi */
} BufferUser;

typedef enum {
    OP_DONE,
    OP_CLOSED,               /* Program kapanıyor */
    OP_CANCELLED             /* Kilitlenmeyi çözmek için işlemden vazgeçildi */
} OpResult;

/* Bellek ayrılamazsa false döner. */
bool buffer_init(Buffer *b, int id, const char *name, int capacity);
void buffer_destroy(Buffer *b);

bool buffer_is_full(const Buffer *b);
bool buffer_is_empty(const Buffer *b);

/* Doluysa yer açılana, boşsa öğe gelene kadar bekler. */
OpResult buffer_put(Buffer *b, int value, BufferUser *user);
OpResult buffer_get(Buffer *b, int *value, BufferUser *user);

/* İki tampona birden ekler / ikisinden birden çıkarır. Kilitler first, second
 * sırasıyla alınır. İki iş parçacığı zıt sıra kullanırsa kilitlenme oluşabilir;
 * Deney 3 bunu bilerek yapar. Kurban seçilirse kendisi geri çekilip yeniden dener. */
OpResult buffer_put_pair(Buffer *first, Buffer *second, int value, BufferUser *user);
OpResult buffer_get_pair(Buffer *first, Buffer *second, int values[2], BufferUser *user);

/* Tamponu kapatır ve bekleyen herkesi uyandırır. */
void buffer_close(Buffer *b);

#endif
