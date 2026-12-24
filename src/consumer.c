/* consumer.c - Giriş tamponundan öğe alır ve hesaplama yapıyormuş gibi bekler.
 * Çıkış tamponu tanımlıysa (B>C3>A) işlediği öğeyi oraya ekler. */
#include "consumer.h"
#include "common/utils.h"
#include "worker.h"

void *consumer_run(void *arg)
{
    Worker *self = arg;
    int item;

    while (buffer_get(self->input, &item, &self->user)) {
        self->consumed++;

        /* Uyurken hiçbir kilit tutulmaz; diğerleri tamponu kullanabilir. */
        sleep_ms(self->interval_ms, self->stop);

        if (self->output != NULL) {
            if (!buffer_put(self->output, item, &self->user))
                break;
            self->produced++;
        }
    }
    return NULL;
}
