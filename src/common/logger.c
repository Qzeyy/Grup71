/* logger.c - Loglama modülünün gerçekleştirimi. */
#include "logger.h"
#include "utils.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>

/* Satırların birbirine karışmaması için tüm yazma işlemi bu kilitle korunur.
 * Bu kilit her zaman en son alınır ve tutulurken başka kilit istenmez;
 * bu yüzden loglama kendi başına kilitlenmeye yol açamaz. */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_file;
static bool log_quiet;
static int64_t start_ns;

bool logger_init(const char *path, bool quiet)
{
    log_quiet = quiet;
    start_ns = now_ns();
    if (path != NULL) {
        log_file = fopen(path, "w");
        if (log_file == NULL) {
            perror(path);
            return false;
        }
    }
    return true;
}

void log_event(const char *who, const char *format, ...)
{
    char message[768];   /* En uzun mesaj, kilitlenme döngüsüdür. */
    va_list args;

    /* Metni kilidi almadan hazırla: kritik bölge olabildiğince kısa kalsın. */
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);

    check_pthread(pthread_mutex_lock(&log_lock), "log kilidi alma");
    /* Zaman kilit içinde okunur; böylece satırlar zaman sırasıyla yazılır. */
    double ms = (now_ns() - start_ns) / 1e6;
    if (!log_quiet)
        printf("[%10.3f ms] [%s] %s\n", ms, who, message);
    if (log_file != NULL)
        fprintf(log_file, "[%10.3f ms] [%s] %s\n", ms, who, message);
    check_pthread(pthread_mutex_unlock(&log_lock), "log kilidi bırakma");
}

void logger_close(void)
{
    if (log_file != NULL) {
        fclose(log_file);
        log_file = NULL;
    }
}
