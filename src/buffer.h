/* buffer.h - İş parçacıkları arasında paylaşılan sınırlı (dairesel) tampon. */
#ifndef BUFFER_H
#define BUFFER_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const char *name;
    int *items;
    int capacity;
    int count;               /* Şu an tamponda duran öğe sayısı */
    int head;                /* Sıradaki öğenin çıkarılacağı yer */
    int tail;                /* Sıradaki öğenin ekleneceği yer */
    long total_in;           /* Toplam eklenen */
    long total_out;          /* Toplam çıkarılan */
    bool closed;             /* Program kapanıyor, artık kimse beklemesin */
    pthread_mutex_t lock;    /* Yukarıdaki değişken alanların hepsini korur */
    pthread_cond_t not_full;   /* Üreticiler burada bekler */
    pthread_cond_t not_empty;  /* Tüketiciler burada bekler */
} Buffer;

/* Tamponu kullanan iş parçacığının kimliği ve bekleme ölçümleri.
 * Yalnızca sahibi yazar, bu yüzden ayrıca kilit gerekmez. */
typedef struct {
    const char *name;
    long block_count;        /* Dolu/boş tampon yüzünden kaç kez bekledi */
    int64_t blocked_ns;      /* Bu beklemelerin toplam süresi */
} BufferUser;

/* Bellek ayrılamazsa false döner. */
bool buffer_init(Buffer *b, const char *name, int capacity);
void buffer_destroy(Buffer *b);

/* Dolu/boş denetimleri. Çağıran, b->lock kilidini tutuyor olmalıdır. */
bool buffer_is_full(const Buffer *b);
bool buffer_is_empty(const Buffer *b);

/* Doluysa yer açılana kadar bekler. Tampon kapatıldıysa false döner. */
bool buffer_put(Buffer *b, int item, BufferUser *user);

/* Boşsa öğe gelene kadar bekler. Tampon kapatıldıysa false döner. */
bool buffer_get(Buffer *b, int *item, BufferUser *user);

/* Tamponu kapatır ve bekleyen herkesi uyandırır. */
void buffer_close(Buffer *b);

#endif
