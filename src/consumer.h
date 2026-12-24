/* consumer.h - Tüketici iş parçacığı. */
#ifndef CONSUMER_H
#define CONSUMER_H

/* pthread_create'e verilen fonksiyon; arg bir Worker* olmalıdır. */
void *consumer_run(void *arg);

#endif
