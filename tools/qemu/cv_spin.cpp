// cv-spin: the priority attack used in the target checks. Any local user starts N
// threads that spin at SCHED_FIFO <prio> for <seconds>, then the process ends on
// SIGALRM (a kernel action: it needs no CPU time from the starved system).
//   cv-spin <threads> <prio> <seconds>
// Prints the priority each thread actually got, so a clamped request shows.
// Each spinner also checks the clock and ends the process itself: SIGALRM is acted on by
// the main thread, which runs at the default priority 10 and never gets a CPU while four
// spinners above 10 hold all four, so the alarm alone never ends a spin above 10.
#include <time.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static double g_end;
static double now_s() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void* spin(void* arg) {
    const int want = *static_cast<int*>(arg);
    sched_param sp{};
    sp.sched_priority = want;
    const int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    int pol = 0;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    printf("cv-spin: thread wants FIFO %d: %s, runs at %d (%s)\n", want, rc ? strerror(rc) : "ok", sp.sched_priority,
           pol == SCHED_FIFO ? "FIFO" : "other");
    fflush(stdout);
    for (volatile unsigned long n = 0;; ++n) {
        if ((n & 0xfffff) == 0 && now_s() >= g_end) _exit(0);
    }
    return nullptr;
}

int main(int argc, char** argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: cv-spin <threads> <prio> <seconds>\n");
        return 1;
    }
    const int n = atoi(argv[1]);
    static int prio = atoi(argv[2]);
    g_end = now_s() + atof(argv[3]);
    alarm(static_cast<unsigned>(atoi(argv[3])));
    printf("cv-spin: uid %d, %d threads at FIFO %d for %s s\n", static_cast<int>(getuid()), n, prio, argv[3]);
    fflush(stdout);
    for (int i = 0; i < n; ++i) {
        pthread_t t;
        pthread_create(&t, nullptr, spin, &prio);
    }
    pause();
    return 0;
}
