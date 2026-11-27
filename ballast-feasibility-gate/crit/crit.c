#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <sched.h>

#define NS 1000000000LL
static int64_t now_ns(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (int64_t)t.tv_sec*NS + t.tv_nsec; }
static volatile uint64_t sink;
static void spin(uint64_t n){ uint64_t a=0; for(uint64_t i=0;i<n;i++) a+=i*i; sink=a; }

int main(int argc, char **argv){
  int secs = argc>1 ? atoi(argv[1]) : 30;
  int prio = argc>2 ? atoi(argv[2]) : 60;
  const int64_t period = 10000000LL, deadline = 5000000LL;

  struct sched_param sp = { .sched_priority = prio };
  int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
  if (rc) fprintf(stderr, "WARN: setschedparam failed rc=%d (run as root)\n", rc);

  int64_t t0 = now_ns(); spin(2000000); int64_t d = now_ns()-t0;      /* calibrate ~1 ms of work */
  uint64_t iters = (uint64_t)(2000000.0 * 1000000.0 / (double)d);

  int64_t next = now_ns() + period, end = now_ns() + (int64_t)secs*NS;
  long long cycles=0, misses=0, win_max=0, total_cycles=0, total_misses=0;
  while (now_ns() < end) {
    struct timespec ts = { next/NS, next%NS };
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
    spin(iters);
    int64_t resp = now_ns() - next;
    cycles++; total_cycles++;
    if (resp > deadline) { misses++; total_misses++; }
    if (resp > win_max) win_max = resp;
    next += period;
    if (cycles >= 100) {
      printf("prio=%d cycles=%lld misses=%lld miss_rate=%.2f%% max_resp_us=%lld\n",
             prio, cycles, misses, 100.0*misses/cycles, (long long)(win_max/1000));
      fflush(stdout); cycles=misses=win_max=0;
    }
  }
  printf("DONE total_cycles=%lld total_misses=%lld\n", total_cycles, total_misses);
  return 0;
}
