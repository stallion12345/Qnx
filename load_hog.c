#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <time.h>

static time_t end_time;

static void *burn(void *arg) {
    volatile unsigned long x = 0;
    unsigned long i = 0;
    (void)arg;
    for (;;) {
        x++;
        if ((++i & 0xFFFFF) == 0 && time(NULL) >= end_time) break;
    }
    return NULL;
}

int main(int argc, char **argv) {
    int secs = (argc > 1) ? atoi(argv[1]) : 20;
    int n = (argc > 2) ? atoi(argv[2]) : 4;
    pthread_t th[16];
    int i;
    if (n < 1) n = 1;
    if (n > 16) n = 16;
    end_time = time(NULL) + secs;
    printf("[hog] burning CPU: %d threads for %d s\n", n, secs);
    for (i = 0; i < n; i++) pthread_create(&th[i], NULL, burn, NULL);
    for (i = 0; i < n; i++) pthread_join(th[i], NULL);
    printf("[hog] done\n");
    return 0;
}