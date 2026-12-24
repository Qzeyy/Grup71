/* logger.h - Birden çok iş parçacığının güvenle kullanabildiği loglama modülü. */
#ifndef LOGGER_H
#define LOGGER_H

#include <stdbool.h>

/* path NULL değilse loglar dosyaya da yazılır. quiet ise ekrana yazılmaz.
 * Dosya açılamazsa false döner. */
bool logger_init(const char *path, bool quiet);

/* "[zaman] [kimlik] mesaj" biçiminde tek satır yazar. */
void log_event(const char *who, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

void logger_close(void);

#endif
