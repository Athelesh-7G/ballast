#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <sys/neutrino.h>
#ifndef PRIO
#define PRIO 60
#endif
#ifndef CPU
#define CPU 1
#endif
static int64_t now_ns(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (int64_t)t.tv_sec*1000000000LL+t.tv_nsec; }
int main(void){
  struct sched_param sp = { .sched_priority = PRIO };
  int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
  int rm = ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)(1u << CPU));
  printf("interf: prio=%d setsched_rc=%d runmask_cpu=%d rc=%d\n", PRIO, rc, CPU, rm); fflush(stdout);
  for (int s = 0; s < 60; s++) {
    for (int k = 0; k < 100; k++) { int64_t t = now_ns(); while (now_ns() - t < 6000000LL) ; usleep(4000); }
    printf("interf tick=%d\n", s); fflush(stdout);
  }
  return 0;
}
