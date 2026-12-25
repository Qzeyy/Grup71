/* monitor.c - Bekleme grafiği ile kilitlenme tespiti ve kurtarma.
 *
 * Grafikte "X -> Y", X'in ilerleyebilmesi için Y'nin bir şey yapması gerektiğini
 * söyler:
 *   kilit bekleyen   -> kilidin sahibi
 *   dolu tampondaki  -> o tamponu tüketen herkes (birinin çalışması yeter)
 *   boş tampondaki   -> o tampona üreten herkes  (birinin çalışması yeter)
 *
 * Tespit iki adımdır:
 *   1) Çalışan herkes "canlı" sayılır. Canlı birini bekleyen de canlıdır; bu kural
 *      değişiklik kalmayana kadar uygulanır. Canlı olmayanlar asla ilerleyemez.
 *   2) Canlı olmayanlar arasında döngü aranır (döngüsel bekleme).
 *
 * Yalnızca döngüye bakmak yetmezdi: dolu tamponu tüketen iki kişiden biri
 * döngüde olsa bile diğeri çalışıyorsa kilitlenme yoktur. */
#include "monitor.h"
#include "buffer.h"
#include "common/logger.h"
#include "common/utils.h"
#include "config.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define SCAN_INTERVAL_MS 10        /* Grafiğin taranma aralığı */
#define LONG_BLOCK_NS 1000000000LL /* 1 sn'den uzun bekleyen loga yazılır */
#define NO_OWNER (-1)

typedef struct {
    const char *name;
    uint32_t inputs;
    uint32_t outputs;
    WaitState state;
    int buffer;              /* Beklenen tampon (state RUNNING değilse) */
    int64_t since_ns;        /* Beklemenin başladığı an */
    bool block_reported;     /* Uzun bekleme uyarısı yazıldı */
    bool deadlock_reported;  /* Çözülemeyen kilitlenme bir kez yazılsın */
    atomic_bool victim;
    long victim_count;
} Node;

/* lock, aşağıdaki tüm alanları korur (victim ayrıca atomiktir). Bu kilit tutulurken
 * tampon kilidi ALINMAZ; yoksa izleyicinin kendisi kilitlenmeye katılabilirdi. */
static struct {
    pthread_mutex_t lock;
    pthread_t thread;
    const atomic_bool *stop;
    Buffer *buffers;
    int buffer_count;
    int owner[MAX_BUFFERS];
    Node nodes[MAX_THREADS];
    int node_count;
    MonitorStats stats;
} m = { .lock = PTHREAD_MUTEX_INITIALIZER };

static void lock_monitor(void)
{
    check_pthread(pthread_mutex_lock(&m.lock), "izleyici kilidi alma");
}

static void unlock_monitor(void)
{
    check_pthread(pthread_mutex_unlock(&m.lock), "izleyici kilidi bırakma");
}

/* ---------- Durum bildirimleri ---------- */

void monitor_init(Buffer *buffers, int buffer_count)
{
    m.buffers = buffers;
    m.buffer_count = buffer_count;
    for (int i = 0; i < MAX_BUFFERS; i++)
        m.owner[i] = NO_OWNER;
}

void monitor_add_thread(int id, const char *name, uint32_t inputs, uint32_t outputs)
{
    Node *n = &m.nodes[id];
    n->name = name;
    n->inputs = inputs;
    n->outputs = outputs;
    n->state = STATE_RUNNING;
    if (id >= m.node_count)
        m.node_count = id + 1;
}

void monitor_waiting(int thread, WaitState state, int buffer)
{
    lock_monitor();
    Node *n = &m.nodes[thread];
    n->state = state;
    n->buffer = buffer;
    n->since_ns = now_ns();
    n->block_reported = false;
    n->deadlock_reported = false;
    unlock_monitor();
}

void monitor_running(int thread)
{
    lock_monitor();
    m.nodes[thread].state = STATE_RUNNING;
    atomic_store(&m.nodes[thread].victim, false);
    unlock_monitor();
}

void monitor_acquired(int thread, int buffer)
{
    lock_monitor();
    m.owner[buffer] = thread;
    m.nodes[thread].state = STATE_RUNNING;
    atomic_store(&m.nodes[thread].victim, false);
    unlock_monitor();
}

void monitor_released(int buffer)
{
    lock_monitor();
    m.owner[buffer] = NO_OWNER;
    unlock_monitor();
}

bool monitor_is_victim(int thread)
{
    return atomic_load(&m.nodes[thread].victim);
}

/* ---------- Bekleme grafiği (hepsi m.lock tutulurken çağrılır) ---------- */

/* i, j'yi bekliyor mu? Grafikteki i -> j kenarı. */
static bool waits_for(int i, int j)
{
    const Node *n = &m.nodes[i];
    uint32_t bit = UINT32_C(1) << n->buffer;
    switch (n->state) {
    case STATE_WAIT_LOCK:  return m.owner[n->buffer] == j;
    case STATE_WAIT_FULL:  return (m.nodes[j].inputs & bit) != 0;
    case STATE_WAIT_EMPTY: return (m.nodes[j].outputs & bit) != 0;
    default:               return false;
    }
}

/* Beklediği koşul hâlâ geçerli mi? Koşul sağlanmış ama iş parçacığı henüz
 * uyanmamış olabilir; bu denetim yanlış alarmı önler. */
static bool still_blocked(const Node *n)
{
    const Buffer *b = &m.buffers[n->buffer];
    switch (n->state) {
    case STATE_WAIT_LOCK:  return m.owner[n->buffer] != NO_OWNER;
    case STATE_WAIT_FULL:  return buffer_is_full(b);
    case STATE_WAIT_EMPTY: return buffer_is_empty(b);
    default:               return false;
    }
}

static void find_live(bool live[])
{
    for (int i = 0; i < m.node_count; i++)
        live[i] = atomic_load(&m.nodes[i].victim) || !still_blocked(&m.nodes[i]);

    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = 0; i < m.node_count; i++) {
            for (int j = 0; j < m.node_count && !live[i]; j++) {
                if (live[j] && waits_for(i, j)) {
                    live[i] = true;
                    changed = true;
                }
            }
        }
    }
}

typedef struct {
    bool visited[MAX_THREADS];
    int position[MAX_THREADS];  /* Yoldaki sırası + 1; 0 = yolda değil */
    int path[MAX_THREADS];
    int length;
    int cycle_start;            /* Bulunan döngünün path içindeki başlangıcı */
} Search;

/* Derinlik öncelikli arama: yoldaki bir düğüme geri dönülürse döngü vardır. */
static bool find_cycle(int i, const bool live[], Search *s)
{
    s->visited[i] = true;
    s->path[s->length++] = i;
    s->position[i] = s->length;

    for (int j = 0; j < m.node_count; j++) {
        /* Bildirilmiş, çözülemeyen döngüler yeniden sayılmasın. */
        if (live[j] || m.nodes[j].deadlock_reported || !waits_for(i, j))
            continue;
        if (s->position[j] != 0) {
            s->cycle_start = s->position[j] - 1;
            return true;
        }
        if (!s->visited[j] && find_cycle(j, live, s))
            return true;
    }
    s->position[i] = 0;
    s->length--;
    return false;
}

/* ---------- Raporlama ve kurtarma ---------- */

static const char *reason_text(WaitState state)
{
    switch (state) {
    case STATE_WAIT_LOCK:  return "kilidi";
    case STATE_WAIT_FULL:  return "dolu";
    case STATE_WAIT_EMPTY: return "boş";
    default:               return "";
    }
}

/* Örnek çıktı: P1 -[B kilidi]-> P2 -[A kilidi]-> P1 */
static void describe_cycle(const int cycle[], int length, char *out, size_t size)
{
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < length && used < size; i++) {
        const Node *n = &m.nodes[cycle[i]];
        used += (size_t)snprintf(out + used, size - used, "%s -[%s %s]-> ",
                                 n->name, m.buffers[n->buffer].name, reason_text(n->state));
    }
    if (used < size)
        snprintf(out + used, size - used, "%s", m.nodes[cycle[0]].name);
}

/* Kurban olunca döngüyü gerçekten çözebilecekler:
 * - kilit bekleyen, elindeki diğer kilidi bırakabilir;
 * - tüketip üreten, elindeki öğeyi atıp yeniden tüketmeye dönebilir. */
static bool can_be_victim(const Node *n)
{
    return n->state == STATE_WAIT_LOCK || (n->state == STATE_WAIT_FULL && n->inputs != 0);
}

static void handle_cycle(const int cycle[], int length)
{
    int victim = -1;
    /* En az kurban olmuş olanı seç: hep aynı iş parçacığı geri çekilmesin. */
    for (int i = 0; i < length; i++) {
        const Node *n = &m.nodes[cycle[i]];
        if (can_be_victim(n) &&
            (victim == -1 || n->victim_count < m.nodes[victim].victim_count))
            victim = cycle[i];
    }

    m.stats.deadlocks++;
    describe_cycle(cycle, length, m.stats.last_cycle, sizeof m.stats.last_cycle);
    log_event("İZLEYİCİ", "KİLİTLENME #%ld: %s", m.stats.deadlocks, m.stats.last_cycle);

    if (victim == -1) {
        log_event("İZLEYİCİ", "bu kilitlenme otomatik çözülemiyor");
        for (int i = 0; i < length; i++)
            m.nodes[cycle[i]].deadlock_reported = true;
        return;
    }
    log_event("İZLEYİCİ", "kurban seçildi: %s", m.nodes[victim].name);
    m.nodes[victim].victim_count++;
    m.stats.recovered++;
    atomic_store(&m.nodes[victim].victim, true);
}

static void report_long_blocks(const bool live[])
{
    int64_t now = now_ns();
    for (int i = 0; i < m.node_count; i++) {
        Node *n = &m.nodes[i];
        if (n->state == STATE_RUNNING || n->block_reported || now - n->since_ns < LONG_BLOCK_NS)
            continue;
        n->block_reported = true;
        log_event("İZLEYİCİ", "BLOKE: %s 1 sn'den uzun süredir bekliyor (%s %s)%s",
                  n->name, m.buffers[n->buffer].name, reason_text(n->state),
                  live[i] ? "" : ", onu uyandırabilecek kimse yok");
    }
}

/* Dolu tamponda uyuyan kurbanları uyandırır. Tampon kilidi alınmadığı için tek bir
 * uyarı kaçabilir; bu yüzden kurban uyanana kadar her taramada tekrarlanır.
 * Kilit bekleyen kurbanlar bayrağa zaten kendileri bakar. */
static void wake_victims(void)
{
    for (int i = 0; i < m.node_count; i++) {
        Node *n = &m.nodes[i];
        if (atomic_load(&n->victim) && n->state == STATE_WAIT_FULL)
            check_pthread(pthread_cond_broadcast(&m.buffers[n->buffer].not_full),
                          "kurbanı uyandırma");
    }
}

static void scan(void)
{
    bool live[MAX_THREADS];
    Search search = { 0 };

    lock_monitor();
    find_live(live);
    report_long_blocks(live);
    for (int i = 0; i < m.node_count; i++) {
        if (live[i] || search.visited[i] || m.nodes[i].deadlock_reported)
            continue;
        if (find_cycle(i, live, &search)) {
            handle_cycle(&search.path[search.cycle_start],
                         search.length - search.cycle_start);
            break;   /* Başka döngü varsa sonraki taramada bulunur. */
        }
    }
    wake_victims();
    unlock_monitor();
}

static void *monitor_run(void *arg)
{
    (void)arg;
    while (!atomic_load(m.stop)) {
        sleep_ms(SCAN_INTERVAL_MS, m.stop);
        if (!atomic_load(m.stop))
            scan();
    }
    return NULL;
}

void monitor_start(const atomic_bool *stop)
{
    m.stop = stop;
    check_pthread(pthread_create(&m.thread, NULL, monitor_run, NULL), "izleyici oluşturma");
}

void monitor_join(void)
{
    check_pthread(pthread_join(m.thread, NULL), "izleyici bekleme");
}

MonitorStats monitor_stats(void)
{
    lock_monitor();
    MonitorStats copy = m.stats;
    unlock_monitor();
    return copy;
}
