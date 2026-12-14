#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
int main(int argc,char**argv){
  DIR*d=opendir(argv[1]); if(!d) return 1;
  char**names=0; int64_t n=0,cap=0; struct dirent*e;
  char path[1024];
  while((e=readdir(d))){ if(e->d_name[0]=='.') continue; if(n>=cap){cap=cap?cap*2:64; names=realloc(names,cap*sizeof(char*));} names[n++]=strdup(e->d_name); }
  closedir(d);
  int64_t t=0;
  char rbuf[8192];
  for(int rep=0;rep<8;rep++) for(int64_t i=0;i<n;i++){
    snprintf(path,sizeof path,"%s/%s",argv[1],names[i]);
    FILE*f=fopen(path,"rb"); if(!f) continue;
    size_t got; while((got=fread(rbuf,1,sizeof rbuf,f))>0) t+=(int64_t)got;
    fclose(f);
  }
  printf("t=%lld n=%lld\n",(long long)t,(long long)n); return 0;
}
