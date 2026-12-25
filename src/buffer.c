/* buffer.c - Sınırlı tamponun gerçekleştirimi.
 *
 * Karşılıklı dışlama mutex ile, dolu/boş beklemesi koşul değişkenleriyle sağlanır.
 * Beklerken pthread_cond_wait kilidi bırakır; yani bekleyen CPU harcamaz ve
 * diğer iş parçacıklarının tampona erişmesini engellemez.
 * Her bekleme, kilitlenme tespiti için izleyiciye (monitor.c) bildirilir. */
#include "buffer.h"
#include "common/logger.h"
#include "common/utils.h"
#include "monitor.h"

#include <errno.h>
#include <stdlib.h>
#include <time.h>

#define LOCK_SLICE_MS 5    /* Kilit beklerken kurban/kapanış denetimi aralığı */
#define PAIR_HOLD_MS 1     /* İlk kilitle ikinci kilit arasındaki yapay iş süresi */
#define RETRY_DELAY_MS 2   /* Kurbanın yeniden denemeden önce beklediği süre */

bool buffer_init(Buffer *b, int id, const char *name, int capacity)
{
    b->id = id;
    b->name = name;
    b->capacity = capacity;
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
    return atomic_load(&b->count) == b->capacity;
}

bool buffer_is_empty(const Buffer *b)
{
    return atomic_load(&b->count) == 0;
}

/* ---------- Kilit alma ve bırakma ---------- */

/* Kilidi en fazla LOCK_SLICE_MS bekler. */
static int timed_lock(pthread_mutex_t *lock)
{
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);   /* timedlock bu saati kullanır */
    deadline.tv_nsec += LOCK_SLICE_MS * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }
    return pthread_mutex_timedlock(lock, &deadline);
}

/* Kilidi alır. Beklerken program kapanırsa veya bu iş parçacığı kurban seçilirse
 * vazgeçip false döner. Düz pthread_mutex_lock kullanılsaydı kilitlenen iş
 * parçacığı bir daha geri çekilemezdi. *victim NULL olabilir. */
static bool lock_buffer(Buffer *b, BufferUser *user, bool *victim)
{
    int rc = pthread_mutex_trylock(&b->lock);

    if (rc == EBUSY) {
        /* Kaynak çekişmesi: kilit şu an başkasında. */
        atomic_fetch_add(&b->contention, 1);
        monitor_waiting(user->id, STATE_WAIT_LOCK, b->id);
        log_event(user->name, "%s kilidi başkasında, bekliyor", b->name);

        int64_t start = now_ns();
        bool chosen = false;
        while ((rc = timed_lock(&b->lock)) == ETIMEDOUT) {
            chosen = monitor_is_victim(user->id);
            if (chosen || atomic_load(user->stop))
                break;
        }
        user->lock_wait_ns += now_ns() - start;
        user->lock_wait_count++;

        if (rc == ETIMEDOUT) {
            monitor_running(user->id);
            if (victim != NULL)
                *victim = chosen;
            return false;
        }
    }
    check_pthread(rc, "tampon kilidi alma");
    monitor_acquired(user->id, b->id);
    log_event(user->name, "%s kilidini aldı", b->name);
    return true;
}

static void unlock_buffer(Buffer *b, const BufferUser *user)
{
    /* Log kilit bırakılmadan yazılır. Sonra yazılsaydı, başka bir iş parçacığının
     * "aldı" satırı bu satırın önüne geçebilir ve log yanıltıcı olurdu. */
    log_event(user->name, "%s kilidini bırakıyor", b->name);
    monitor_released(b->id);
    check_pthread(pthread_mutex_unlock(&b->lock), "tampon kilidi bırakma");
}

/* ---------- Dolu/boş beklemesi ---------- */

/* state: STATE_WAIT_FULL (ekleyecek olan) veya STATE_WAIT_EMPTY (çıkaracak olan). */
static bool is_blocked(const Buffer *b, WaitState state)
{
    return state == STATE_WAIT_FULL ? buffer_is_full(b) : buffer_is_empty(b);
}

/* Tampon hazır olana kadar bekler; çağıran b->lock kilidini tutmalıdır.
 * if yerine while kullanılır: iş parçacığı nedensiz uyanabilir ya da
 * uyanana kadar yeri/öğeyi başka biri kapmış olabilir. */
static OpResult wait_ready(Buffer *b, WaitState state, BufferUser *user)
{
    if (is_blocked(b, state) && !b->closed) {
        pthread_cond_t *condition = state == STATE_WAIT_FULL ? &b->not_full : &b->not_empty;

        log_event(user->name, "%s tamponu %s, kilidi bırakıp bekliyor",
                  b->name, state == STATE_WAIT_FULL ? "dolu" : "boş");
        monitor_released(b->id);
        monitor_waiting(user->id, state, b->id);

        int64_t start = now_ns();
        bool victim = false;
        while (is_blocked(b, state) && !b->closed && !victim) {
            check_pthread(pthread_cond_wait(condition, &b->lock), "koşul bekleme");
            victim = monitor_is_victim(user->id);
        }
        user->blocked_ns += now_ns() - start;
        user->block_count++;

        monitor_acquired(user->id, b->id);
        log_event(user->name, "uyandı, %s kilidini yeniden aldı", b->name);
        if (victim && is_blocked(b, state) && !b->closed)
            return OP_CANCELLED;
    }
    return b->closed ? OP_CLOSED : OP_DONE;
}

/* ---------- Ekleme ve çıkarma (kilit tutulurken) ---------- */

/* signal yerine broadcast: iki tampon birden bekleyen bir iş parçacığı uyanıp
 * diğer tampon yüzünden ilerleyemeyebilir. signal yalnızca onu uyandırsaydı,
 * ilerleyebilecek olan başka biri uyumaya devam ederdi (kayıp uyandırma). */
static void insert_item(Buffer *b, int value, const BufferUser *user)
{
    b->items[b->tail] = (Item){ value, now_ns() };
    b->tail = (b->tail + 1) % b->capacity;
    int count = atomic_fetch_add(&b->count, 1) + 1;
    b->total_in++;
    log_event(user->name, "ÜRETTİ: %d -> %s (%d/%d)", value, b->name, count, b->capacity);
    check_pthread(pthread_cond_broadcast(&b->not_empty), "tüketicileri uyandırma");
}

static int remove_item(Buffer *b, const BufferUser *user)
{
    Item item = b->items[b->head];
    b->head = (b->head + 1) % b->capacity;
    int count = atomic_fetch_sub(&b->count, 1) - 1;
    b->total_out++;
    b->queued_ns += now_ns() - item.added_ns;
    log_event(user->name, "TÜKETTİ: %d <- %s (%d/%d)", item.value, b->name, count, b->capacity);
    check_pthread(pthread_cond_broadcast(&b->not_full), "üreticileri uyandırma");
    return item.value;
}

/* ---------- Tek tamponlu işlemler ---------- */

OpResult buffer_put(Buffer *b, int value, BufferUser *user)
{
    if (!lock_buffer(b, user, NULL))
        return OP_CLOSED;   /* Tek kilit isteyen döngüye giremez, yalnızca kapanışta olur */
    OpResult result = wait_ready(b, STATE_WAIT_FULL, user);
    if (result == OP_DONE) {
        insert_item(b, value, user);
        user->operations++;
    }
    unlock_buffer(b, user);
    return result;
}

OpResult buffer_get(Buffer *b, int *value, BufferUser *user)
{
    if (!lock_buffer(b, user, NULL))
        return OP_CLOSED;
    OpResult result = wait_ready(b, STATE_WAIT_EMPTY, user);
    if (result == OP_DONE) {
        *value = remove_item(b, user);
        user->operations++;
    }
    unlock_buffer(b, user);
    return result;
}

/* ---------- İki tamponlu işlemler ---------- */

/* Hazır olmayan tamponu, diğer kilidi bırakarak bekler. Böylece dolu/boş beklerken
 * elde kilit kalmaz; kilitlenme yalnızca kilit alma sırasından doğar. */
static OpResult wait_single(Buffer *blocked, Buffer *other, WaitState state, BufferUser *user)
{
    unlock_buffer(other, user);
    OpResult result = wait_ready(blocked, state, user);
    unlock_buffer(blocked, user);
    return result;
}

/* İki kilidi de alır ve iki tampon da hazır olana kadar uğraşır.
 * OP_DONE dönerse iki kilit de elde, diğer durumlarda hiçbiri elde değildir. */
static OpResult lock_pair(Buffer *first, Buffer *second, WaitState state, BufferUser *user)
{
    for (;;) {
        if (!lock_buffer(first, user, NULL))
            return OP_CLOSED;

        /* İlk kilit eldeyken kısa bir iş yapılır; zıt sırayla gelen bir iş
         * parçacığının araya girip kilitlenme oluşturması böyle sağlanır. */
        sleep_ms(PAIR_HOLD_MS, user->stop);

        bool victim = false;
        if (!lock_buffer(second, user, &victim)) {
            if (victim)
                log_event(user->name, "KURTARMA: geri çekiliyor, %s kilidini bırakacak",
                          first->name);
            unlock_buffer(first, user);
            if (!victim)
                return OP_CLOSED;
            sleep_ms(RETRY_DELAY_MS, user->stop);
            continue;
        }

        OpResult result = OP_DONE;
        if (first->closed || second->closed) {
            unlock_buffer(second, user);
            unlock_buffer(first, user);
            return OP_CLOSED;
        } else if (is_blocked(first, state)) {
            result = wait_single(first, second, state, user);
        } else if (is_blocked(second, state)) {
            result = wait_single(second, first, state, user);
        } else {
            return OP_DONE;
        }
        if (result != OP_DONE)
            return result;
        /* Beklenen tampon hazır oldu; iki kilidi baştan al ve yeniden bak. */
    }
}

OpResult buffer_put_pair(Buffer *first, Buffer *second, int value, BufferUser *user)
{
    OpResult result = lock_pair(first, second, STATE_WAIT_FULL, user);
    if (result == OP_DONE) {
        insert_item(first, value, user);
        insert_item(second, value, user);
        user->operations++;
        unlock_buffer(second, user);
        unlock_buffer(first, user);
    }
    return result;
}

OpResult buffer_get_pair(Buffer *first, Buffer *second, int values[2], BufferUser *user)
{
    OpResult result = lock_pair(first, second, STATE_WAIT_EMPTY, user);
    if (result == OP_DONE) {
        values[0] = remove_item(first, user);
        values[1] = remove_item(second, user);
        user->operations++;
        unlock_buffer(second, user);
        unlock_buffer(first, user);
    }
    return result;
}

void buffer_close(Buffer *b)
{
    check_pthread(pthread_mutex_lock(&b->lock), "tampon kilidi alma");
    b->closed = true;
    check_pthread(pthread_cond_broadcast(&b->not_full), "üreticileri uyandırma");
    check_pthread(pthread_cond_broadcast(&b->not_empty), "tüketicileri uyandırma");
    check_pthread(pthread_mutex_unlock(&b->lock), "tampon kilidi bırakma");
}
