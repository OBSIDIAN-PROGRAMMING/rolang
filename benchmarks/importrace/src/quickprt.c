#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
int main(void){
  char**parts=malloc(300000*sizeof(char*)); char buf[128];
  for(int64_t i=0;i<300000;i++){
    snprintf(buf,sizeof buf,"%08lld|%llx|%.2f|%lld",(long long)i,(unsigned long long)i,i*0.5,(long long)i);
    parts[i]=strdup(buf);
  }
  int64_t t=0;
  for(int64_t i=0;i<300000;i++) t+=strlen(parts[i]);
  printf("t=%lld\n",(long long)t); return 0;
}
