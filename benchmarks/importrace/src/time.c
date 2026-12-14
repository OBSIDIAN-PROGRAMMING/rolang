#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
int main(void){
  char**parts=malloc(800000*sizeof(char*)); char buf[64];
  for(int64_t i=0;i<800000;i++){
    time_t tt=1700000000; struct tm tmv; gmtime_r(&tt,&tmv);
    strftime(buf,sizeof buf,"%Y-%m-%d %H:%M:%S",&tmv);
    parts[i]=strdup(buf);
  }
  int64_t t=0;
  for(int64_t i=0;i<800000;i++) t+=strlen(parts[i]);
  printf("t=%lld\n",(long long)t); return 0;
}
