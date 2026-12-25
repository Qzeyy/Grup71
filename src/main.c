/* main.c - Yapılandırmayı okur, iş parçacıklarını başlatır, süre dolunca
 * hepsini düzenli biçimde kapatır ve özet yazar. */
#include "buffer.h"
#include "common/logger.h"
#include "common/utils.h"
#include "config.h"
#include "consumer.h"
#include "monitor.h"
#include "producer.h"
#include "worker.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>

typedef struct {
    Config config;
    Buffer buffers[MAX_BUFFERS];
    Worker workers[MAX_THREADS];
    atomic_int next_item;
    atomic_bool stop;
    double elapsed_s;   /* Gerçekte ölçülen çalışma süresi */
} App;

static void usage(const char *program)
{
    fprintf(stderr,
            "Kullanım: %s [-q] [-l log_dosyası] yapılandırma_dosyası\n"
            "  -q  logları ekrana yazma, yalnızca özeti göster\n"
            "  -l  logları ayrıca dosyaya yaz\n", program);
}

static Buffer *buffer_at(App *app, int index)
{
    return index == NO_BUFFER ? NULL : &app->buffers[index];
}

/* Tampon numaralarını izleyicinin kullandığı bit kümesine çevirir. */
static uint32_t buffer_mask(const int indexes[2])
{
    uint32_t mask = 0;
    for (int i = 0; i < 2; i++)
        if (indexes[i] != NO_BUFFER)
            mask |= UINT32_C(1) << indexes[i];
    return mask;
}

static void start_workers(App *app)
{
    const Config *c = &app->config;

    /* İzleyici tüm iş parçacıklarını, hiçbiri başlamadan önce tanımalıdır. */
    monitor_init(app->buffers, c->buffer_count);
    for (int i = 0; i < c->thread_count; i++)
        monitor_add_thread(i, c->threads[i].name, buffer_mask(c->threads[i].input),
                           buffer_mask(c->threads[i].output));
    monitor_start(&app->stop);

    for (int i = 0; i < c->thread_count; i++) {
        const ThreadConfig *t = &c->threads[i];
        Worker *w = &app->workers[i];
        w->user.id = i;
        w->user.name = t->name;
        w->user.stop = &app->stop;
        for (int k = 0; k < 2; k++) {
            w->input[k] = buffer_at(app, t->input[k]);
            w->output[k] = buffer_at(app, t->output[k]);
        }
        w->interval_ms = t->interval_ms;
        w->next_item = &app->next_item;
        /* Giriş tamponu olmayan iş parçacığı üreticidir. */
        check_pthread(pthread_create(&w->thread, NULL,
                                     w->input[0] == NULL ? producer_run : consumer_run, w),
                      "iş parçacığı oluşturma");
    }
}

static void stop_workers(App *app)
{
    /* Önce bayrak: uyuyanlar çıksın. Sonra kapatma: tamponda bekleyenler uyansın. */
    atomic_store(&app->stop, true);
    for (int i = 0; i < app->config.buffer_count; i++)
        buffer_close(&app->buffers[i]);
    for (int i = 0; i < app->config.thread_count; i++)
        check_pthread(pthread_join(app->workers[i].thread, NULL), "iş parçacığı bekleme");
    monitor_join();
}

static double cpu_seconds(void)
{
    struct rusage usage;
    getrusage(RUSAGE_SELF, &usage);
    return usage.ru_utime.tv_sec + usage.ru_stime.tv_sec +
           (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e6;
}

/* Performans metrikleri. Tanımlar:
 *   verim            : son tüketicilerin (yeniden üretmeyenlerin) saniyede aldığı öğe
 *   ortalama bekleme : bir ekleme/çıkarma işlemi başına düşen kilit + dolu/boş beklemesi
 *   bloke olma oranı : iş parçacıklarının çalışma süresinin bekleyerek geçen kısmı */
static void print_metrics(const App *app)
{
    long produced = 0, finished = 0, operations = 0, dropped = 0;
    double blocked_ms = 0, lock_ms = 0;

    for (int i = 0; i < app->config.thread_count; i++) {
        const Worker *w = &app->workers[i];
        if (w->input[0] == NULL)
            produced += w->produced;
        if (w->output[0] == NULL)
            finished += w->consumed;
        operations += w->user.operations;
        dropped += w->dropped;
        blocked_ms += w->user.blocked_ns / 1e6;
        lock_ms += w->user.lock_wait_ns / 1e6;
    }

    double wait_ms = blocked_ms + lock_ms;
    double thread_ms = app->elapsed_s * 1000 * app->config.thread_count;
    MonitorStats stats = monitor_stats();

    printf("\n=== PERFORMANS (%.1f sn) ===\n", app->elapsed_s);
    printf("Üretim hızı             : %.1f öğe/sn\n", produced / app->elapsed_s);
    printf("Verim                   : %.1f öğe/sn\n", finished / app->elapsed_s);
    printf("Ortalama bekleme        : %.3f ms/işlem\n",
           operations > 0 ? wait_ms / operations : 0.0);
    printf("Toplam bloke olma       : %.1f ms (dolu/boş %.1f + kilit %.1f)\n",
           wait_ms, blocked_ms, lock_ms);
    printf("Bloke olma oranı        : %%%.1f\n", 100 * wait_ms / thread_ms);
    printf("Kilitlenme              : %ld kez, %.2f kez/sn (%ld çözüldü, %ld öğe atıldı)\n",
           stats.deadlocks, stats.deadlocks / app->elapsed_s, stats.recovered, dropped);
    if (stats.deadlocks > 0)
        printf("Son kilitlenme döngüsü  : %s\n", stats.last_cycle);
    printf("CPU kullanımı           : %%%.1f (tek çekirdeğe göre)\n",
           100 * cpu_seconds() / app->elapsed_s);
}

/* Özeti yazar. Her tamponda eklenen - çıkarılan == kalan olmalıdır; bu eşitlik
 * bozulursa senkronizasyon hatası var demektir ve false döner. */
static bool print_summary(const App *app)
{
    bool consistent = true;

    printf("\n=== ÖZET ===\n");
    for (int i = 0; i < app->config.thread_count; i++) {
        const Worker *w = &app->workers[i];
        printf("%-6s üretilen=%-7ld tüketilen=%-7ld bloke=%ld kez, %.1f ms   "
               "kilit bekleme=%ld kez, %.1f ms\n",
               w->user.name, w->produced, w->consumed,
               w->user.block_count, w->user.blocked_ns / 1e6,
               w->user.lock_wait_count, w->user.lock_wait_ns / 1e6);
    }
    for (int i = 0; i < app->config.buffer_count; i++) {
        const Buffer *b = &app->buffers[i];
        bool ok = b->total_in - b->total_out == b->count;
        printf("Tampon %s: eklenen=%ld çıkarılan=%ld kalan=%d -> %s, "
               "öğe başına tamponda bekleme=%.2f ms, kilit çekişmesi=%ld\n",
               b->name, b->total_in, b->total_out, b->count, ok ? "TUTARLI" : "TUTARSIZ!",
               b->total_out > 0 ? b->queued_ns / 1e6 / b->total_out : 0.0, b->contention);
        consistent = consistent && ok;
    }
    return consistent;
}

int main(int argc, char **argv)
{
    static App app;   /* static: büyük yapı yığında yer kaplamasın, sıfırlanmış başlasın */
    const char *log_path = NULL;
    bool quiet = false;
    int option;

    while ((option = getopt(argc, argv, "ql:")) != -1) {
        switch (option) {
        case 'q': quiet = true; break;
        case 'l': log_path = optarg; break;
        default: usage(argv[0]); return EXIT_FAILURE;
        }
    }
    if (optind != argc - 1) {
        usage(argv[0]);
        return EXIT_FAILURE;
    }

    if (!config_load(argv[optind], &app.config) || !logger_init(log_path, quiet))
        return EXIT_FAILURE;

    for (int i = 0; i < app.config.buffer_count; i++) {
        const BufferConfig *b = &app.config.buffers[i];
        if (!buffer_init(&app.buffers[i], i, b->name, b->capacity)) {
            fprintf(stderr, "HATA: %s tamponu için bellek ayrılamadı\n", b->name);
            return EXIT_FAILURE;
        }
    }

    int64_t start = now_ns();
    start_workers(&app);
    sleep_ms(app.config.duration_s * 1000, &app.stop);
    app.elapsed_s = (now_ns() - start) / 1e9;
    stop_workers(&app);

    bool consistent = print_summary(&app);
    print_metrics(&app);
    for (int i = 0; i < app.config.buffer_count; i++)
        buffer_destroy(&app.buffers[i]);
    logger_close();
    return consistent ? EXIT_SUCCESS : EXIT_FAILURE;
}
