#include <stdio.h>
#include <stdint.h>
#include <string.h>
int main(void){
  int64_t t=0; char joined[512], name[64];
  for(int64_t i=0;i<600000;i++){
    snprintf(name,sizeof name,"file%lld.txt",(long long)i);
    snprintf(joined,sizeof joined,"/tmp/a/b/%s",name);
    const char*slash=strrchr(joined,'/');
    t+=strlen(joined)+(slash-joined)+strlen(slash+1);
  }
  printf("t=%lld\n",(long long)t); return 0;
}
