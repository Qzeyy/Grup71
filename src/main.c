/* main.c - Yapılandırmayı okur, iş parçacıklarını başlatır, süre dolunca
 * hepsini düzenli biçimde kapatır ve özet yazar. */
#include "buffer.h"
#include "common/logger.h"
#include "common/utils.h"
#include "config.h"
#include "consumer.h"
#include "producer.h"
#include "worker.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

typedef struct {
    Config config;
    Buffer buffers[MAX_BUFFERS];
    Worker workers[MAX_THREADS];
    atomic_int next_item;
    atomic_bool stop;
} App;

static void usage(const char *program)
{
    fprintf(stderr,
            "Kullanım: %s [-q] [-l log_dosyası] yapılandırma_dosyası\n"
            "  -q  logları ekrana yazma, yalnızca özeti göster\n"
            "  -l  logları ayrıca dosyaya yaz\n", program);
}

static void start_workers(App *app)
{
    const Config *c = &app->config;
    for (int i = 0; i < c->thread_count; i++) {
        const ThreadConfig *t = &c->threads[i];
        Worker *w = &app->workers[i];
        w->user.name = t->name;
        w->input = t->input == NO_BUFFER ? NULL : &app->buffers[t->input];
        w->output = t->output == NO_BUFFER ? NULL : &app->buffers[t->output];
        w->interval_ms = t->interval_ms;
        w->next_item = &app->next_item;
        w->stop = &app->stop;
        /* Giriş tamponu olmayan iş parçacığı üreticidir. */
        check_pthread(pthread_create(&w->thread, NULL,
                                     w->input == NULL ? producer_run : consumer_run, w),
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
}

/* Özeti yazar. Her tamponda eklenen - çıkarılan == kalan olmalıdır; bu eşitlik
 * bozulursa senkronizasyon hatası var demektir ve false döner. */
static bool print_summary(const App *app)
{
    bool consistent = true;

    printf("\n=== ÖZET ===\n");
    for (int i = 0; i < app->config.thread_count; i++) {
        const Worker *w = &app->workers[i];
        printf("%-6s üretilen=%-7ld tüketilen=%-7ld bloke=%ld kez, %.1f ms\n",
               w->user.name, w->produced, w->consumed,
               w->user.block_count, w->user.blocked_ns / 1e6);
    }
    for (int i = 0; i < app->config.buffer_count; i++) {
        const Buffer *b = &app->buffers[i];
        bool ok = b->total_in - b->total_out == b->count;
        printf("Tampon %s: eklenen=%ld çıkarılan=%ld kalan=%d -> %s\n",
               b->name, b->total_in, b->total_out, b->count, ok ? "TUTARLI" : "TUTARSIZ!");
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
        if (!buffer_init(&app.buffers[i], b->name, b->capacity)) {
            fprintf(stderr, "HATA: %s tamponu için bellek ayrılamadı\n", b->name);
            return EXIT_FAILURE;
        }
    }

    start_workers(&app);
    sleep_ms(app.config.duration_s * 1000, &app.stop);
    stop_workers(&app);

    bool consistent = print_summary(&app);
    for (int i = 0; i < app.config.buffer_count; i++)
        buffer_destroy(&app.buffers[i]);
    logger_close();
    return consistent ? EXIT_SUCCESS : EXIT_FAILURE;
}
