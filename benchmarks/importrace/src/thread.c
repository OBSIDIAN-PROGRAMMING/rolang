#include <stdio.h>
#include <stdint.h>
#include <pthread.h>
static int64_t res[8];
static void*work(void*p){ int64_t x=(int64_t)(uintptr_t)p; int64_t s=0; for(int64_t i=0;i<x;i++) s+=i%7; return (void*)(uintptr_t)s; }
int main(void){
  pthread_t th[8];
  for(int64_t i=0;i<8;i++) pthread_create(&th[i],0,work,(void*)(uintptr_t)30000000);
  int64_t s=0;
  for(int i=0;i<8;i++){ void*r; pthread_join(th[i],&r); s+=(int64_t)(uintptr_t)r; }
  printf("s=%lld\n",(long long)s); return 0;
}
