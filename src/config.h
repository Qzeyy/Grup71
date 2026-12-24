/* config.h - Yapılandırma dosyasının bellekteki karşılığı ve ayrıştırıcısı. */
#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>

#define MAX_NAME 16
#define MAX_BUFFERS 26
#define MAX_THREADS 128
#define MIN_THREADS 3            /* Ödev en az 3 iş parçacığı istiyor. */
#define DEFAULT_INTERVAL_MS 10   /* Süresi verilmeyen iş parçacıkları için. */
#define NO_BUFFER (-1)

typedef struct {
    char name[MAX_NAME];
    int capacity;
} BufferConfig;

/* input ve output, buffers dizisindeki indislerdir:
 *   P1>A    input = NO_BUFFER, output = A   (üretici)
 *   A>C1    input = A, output = NO_BUFFER   (tüketici)
 *   B>C3>A  input = B, output = A           (tüketip yeniden üreten) */
typedef struct {
    char name[MAX_NAME];
    int input;
    int output;
    int interval_ms;   /* Ayrıştırma sırasında 0 = henüz verilmedi. */
} ThreadConfig;

typedef struct {
    BufferConfig buffers[MAX_BUFFERS];
    int buffer_count;
    ThreadConfig threads[MAX_THREADS];
    int thread_count;
    int duration_s;
} Config;

/* Dosyayı okur ve doğrular. Hata olursa satır numarasıyla yazar, false döner. */
bool config_load(const char *path, Config *config);

#endif
