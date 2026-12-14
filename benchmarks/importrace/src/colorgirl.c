#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
int main(void){
  char**parts=malloc(200000*sizeof(char*)); char buf[256];
  for(int64_t i=0;i<200000;i++){
    snprintf(buf,sizeof buf,"\033[31mred \033[44m on blue\033[0m and bright \033[93m");
    parts[i]=strdup(buf);
  }
  int64_t t=0;
  for(int64_t i=0;i<200000;i++) t+=strlen(parts[i]);
  printf("t=%lld\n",(long long)t); return 0;
}
