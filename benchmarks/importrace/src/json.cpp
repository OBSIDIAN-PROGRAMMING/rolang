#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
int main(void){
  static int64_t arr[200]; for(int i=0;i<200;i++) arr[i]=(i*7)%1000;
  char**parts=(char**)malloc(30000*sizeof(char*)); char buf[4096];
  for(int64_t it=0;it<30000;it++){
    int n=snprintf(buf,sizeof buf,"[");
    for(int i=0;i<200;i++) n+=snprintf(buf+n,sizeof buf-n,"%s%lld", i?",":"",(long long)arr[i]);
    n+=snprintf(buf+n,sizeof buf-n,"]");
    parts[it]=strdup(buf);
  }
  int64_t t=0;
  for(int64_t it=0;it<30000;it++) t+=strlen(parts[it]);
  const char*p=parts[123]; int64_t v=0; int seen=0;
  while(*p){ if(*p>='0'&&*p<='9'){ char*e; v=strtoll(p,&e,10); p=e; if(++seen==4) break; } else p++; }
  printf("t=%lld v=%lld\n",(long long)t,(long long)v); return 0;
}
