/* producer.h - Üretici iş parçacığı. */
#ifndef PRODUCER_H
#define PRODUCER_H

/* pthread_create'e verilen fonksiyon; arg bir Worker* olmalıdır. */
void *producer_run(void *arg);

#endif
