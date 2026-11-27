#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#ifndef SECS
#define SECS 120
#endif
static volatile uint64_t sink;
int main(void){
  struct timespec a,b;
  for(int s=0;s<SECS;s++){
    for(int k=0;k<10;k++){
      clock_gettime(CLOCK_MONOTONIC,&a);
      do { for(int i=0;i<10000;i++) sink+=i; clock_gettime(CLOCK_MONOTONIC,&b);
      } while ((b.tv_sec-a.tv_sec)*1000000000LL + (b.tv_nsec-a.tv_nsec) < 10000000LL);
      usleep(90000);
    }
    printf("work tick=%d\n", s); fflush(stdout);
  }
  return 0;
}
