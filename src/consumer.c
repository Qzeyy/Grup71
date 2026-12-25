/* consumer.c - Giriş tamponundan öğe alır ve hesaplama yapıyormuş gibi bekler.
 * Çıkış tamponu tanımlıysa (B>C3>A) işlediği öğeyi oraya ekler.
 * A+B>C1 biçiminde iki tampondan birden birer öğe alır. */
#include "consumer.h"
#include "common/logger.h"
#include "common/utils.h"
#include "worker.h"

void *consumer_run(void *arg)
{
    Worker *self = arg;
    bool pair = self->input[1] != NULL;
    int items[2];

    for (;;) {
        OpResult result = pair
            ? buffer_get_pair(self->input[0], self->input[1], items, &self->user)
            : buffer_get(self->input[0], &items[0], &self->user);
        if (result != OP_DONE)
            break;
        self->consumed += pair ? 2 : 1;

        /* Uyurken hiçbir kilit tutulmaz; diğerleri tamponu kullanabilir. */
        sleep_ms(self->interval_ms, self->user.stop);

        if (self->output[0] != NULL) {
            result = buffer_put(self->output[0], items[0], &self->user);
            if (result == OP_CLOSED)
                break;
            if (result == OP_CANCELLED) {
                /* Tüm tamponlar dolu ve herkes birbirini bekliyordu: öğeyi atıp
                 * yeniden tüketmek yer açar ve döngüyü çözer. */
                self->dropped++;
                log_event(self->user.name, "KURTARMA: %d öğesini attı", items[0]);
            } else {
                self->produced++;
            }
        }
    }
    return NULL;
}
