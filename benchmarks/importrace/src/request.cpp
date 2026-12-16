#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
typedef struct { char*buf; size_t len,cap; } Acc;
static size_t cb(void*p,size_t s,size_t n,void*ud){
  Acc*a=(Acc*)ud; size_t total=s*n;
  if(a->len+total+1>a->cap){ a->cap=(a->len+total)*2+64; a->buf=(char*)realloc(a->buf,a->cap); }
  memcpy(a->buf+a->len,p,total); a->len+=total; a->buf[a->len]=0;
  return total;
}
int main(int argc,char**argv){
  char url[128]; snprintf(url,sizeof url,"http://127.0.0.1:%s/",argv[1]);
  CURL*curl=curl_easy_init();
  int64_t t=0;
  for(int64_t i=0;i<6000;i++){
    Acc acc={0,0,0};
    curl_easy_setopt(curl,CURLOPT_URL,url);
    curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,cb);
    curl_easy_setopt(curl,CURLOPT_WRITEDATA,&acc);
    curl_easy_perform(curl);
    t+=(int64_t)acc.len;
    free(acc.buf);
  }
  printf("t=%lld\n",(long long)t); return 0;
}
