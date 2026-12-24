/* producer.c - Belirli aralıklarla tamsayı üretip çıkış tamponuna ekler. */
#include "producer.h"
#include "common/utils.h"
#include "worker.h"

void *producer_run(void *arg)
{
    Worker *self = arg;

    while (!atomic_load(self->stop)) {
        sleep_ms(self->interval_ms, self->stop);

        /* Sayaç atomik olduğu için her öğe benzersizdir; bu sayede loglardan
         * hiçbir öğenin kaybolmadığı veya iki kez tüketilmediği doğrulanabilir. */
        int item = atomic_fetch_add(self->next_item, 1) + 1;
        if (!buffer_put(self->output, item, &self->user))
            break;
        self->produced++;
    }
    return NULL;
}
