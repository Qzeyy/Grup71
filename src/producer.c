/* producer.c - Belirli aralıklarla tamsayı üretip çıkış tamponuna ekler.
 * P1>A+B biçiminde aynı öğeyi iki tampona birden ekler. */
#include "producer.h"
#include "common/utils.h"
#include "worker.h"

void *producer_run(void *arg)
{
    Worker *self = arg;
    bool pair = self->output[1] != NULL;

    while (!atomic_load(self->user.stop)) {
        sleep_ms(self->interval_ms, self->user.stop);

        /* Sayaç atomik olduğu için her öğe benzersizdir; bu sayede loglardan
         * hiçbir öğenin kaybolmadığı veya iki kez tüketilmediği doğrulanabilir. */
        int item = atomic_fetch_add(self->next_item, 1) + 1;
        OpResult result = pair
            ? buffer_put_pair(self->output[0], self->output[1], item, &self->user)
            : buffer_put(self->output[0], item, &self->user);
        if (result != OP_DONE)
            break;
        self->produced += pair ? 2 : 1;
    }
    return NULL;
}
