/* buffer.c - Sınırlı tamponun gerçekleştirimi.
 *
 * Karşılıklı dışlama mutex ile, dolu/boş beklemesi koşul değişkenleriyle sağlanır.
 * Beklerken pthread_cond_wait kilidi bırakır; yani bekleyen CPU harcamaz ve
 * diğer iş parçacıklarının tampona erişmesini engellemez. */
#include "buffer.h"
#include "common/logger.h"
#include "common/utils.h"

#include <stdlib.h>

bool buffer_init(Buffer *b, const char *name, int capacity)
{
    *b = (Buffer){ .name = name, .capacity = capacity };
    b->items = malloc((size_t)capacity * sizeof *b->items);
    if (b->items == NULL)
        return false;
    check_pthread(pthread_mutex_init(&b->lock, NULL), "mutex oluşturma");
    check_pthread(pthread_cond_init(&b->not_full, NULL), "koşul değişkeni oluşturma");
    check_pthread(pthread_cond_init(&b->not_empty, NULL), "koşul değişkeni oluşturma");
    return true;
}

void buffer_destroy(Buffer *b)
{
    pthread_cond_destroy(&b->not_empty);
    pthread_cond_destroy(&b->not_full);
    pthread_mutex_destroy(&b->lock);
    free(b->items);
    b->items = NULL;
}

bool buffer_is_full(const Buffer *b)
{
    return b->count == b->capacity;
}

bool buffer_is_empty(const Buffer *b)
{
    return b->count == 0;
}

static void lock_buffer(Buffer *b, const BufferUser *user)
{
    check_pthread(pthread_mutex_lock(&b->lock), "tampon kilidi alma");
    log_event(user->name, "%s kilidini aldı", b->name);
}

static void unlock_buffer(Buffer *b, const BufferUser *user)
{
    /* Log kilit bırakılmadan yazılır. Sonra yazılsaydı, başka bir iş parçacığının
     * "aldı" satırı bu satırın önüne geçebilir ve log yanıltıcı olurdu. */
    log_event(user->name, "%s kilidini bırakıyor", b->name);
    check_pthread(pthread_mutex_unlock(&b->lock), "tampon kilidi bırakma");
}

/* blocked(b) doğru olduğu sürece condition üzerinde bekler ve süreyi ölçer.
 * if yerine while kullanılır: iş parçacığı nedensiz uyanabilir ya da
 * uyanana kadar yeri/öğeyi başka biri kapmış olabilir. */
static void wait_while(Buffer *b, bool (*blocked)(const Buffer *),
                       pthread_cond_t *condition, const char *reason, BufferUser *user)
{
    if (!blocked(b) || b->closed)
        return;

    log_event(user->name, "%s tamponu %s, kilidi bırakıp bekliyor", b->name, reason);
    int64_t start = now_ns();
    while (blocked(b) && !b->closed)
        check_pthread(pthread_cond_wait(condition, &b->lock), "koşul bekleme");
    user->blocked_ns += now_ns() - start;
    user->block_count++;
    log_event(user->name, "uyandı, %s kilidini yeniden aldı", b->name);
}

bool buffer_put(Buffer *b, int item, BufferUser *user)
{
    lock_buffer(b, user);
    wait_while(b, buffer_is_full, &b->not_full, "dolu", user);

    bool ok = !b->closed;
    if (ok) {
        b->items[b->tail] = item;
        b->tail = (b->tail + 1) % b->capacity;
        b->count++;
        b->total_in++;
        log_event(user->name, "ÜRETTİ: %d -> %s (%d/%d)", item, b->name, b->count, b->capacity);
        check_pthread(pthread_cond_signal(&b->not_empty), "tüketici uyandırma");
    }
    unlock_buffer(b, user);
    return ok;
}

bool buffer_get(Buffer *b, int *item, BufferUser *user)
{
    lock_buffer(b, user);
    wait_while(b, buffer_is_empty, &b->not_empty, "boş", user);

    bool ok = !b->closed;
    if (ok) {
        *item = b->items[b->head];
        b->head = (b->head + 1) % b->capacity;
        b->count--;
        b->total_out++;
        log_event(user->name, "TÜKETTİ: %d <- %s (%d/%d)", *item, b->name, b->count, b->capacity);
        check_pthread(pthread_cond_signal(&b->not_full), "üretici uyandırma");
    }
    unlock_buffer(b, user);
    return ok;
}

void buffer_close(Buffer *b)
{
    check_pthread(pthread_mutex_lock(&b->lock), "tampon kilidi alma");
    b->closed = true;
    check_pthread(pthread_cond_broadcast(&b->not_full), "üreticileri uyandırma");
    check_pthread(pthread_cond_broadcast(&b->not_empty), "tüketicileri uyandırma");
    check_pthread(pthread_mutex_unlock(&b->lock), "tampon kilidi bırakma");
}
