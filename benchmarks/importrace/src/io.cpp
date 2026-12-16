#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
int main(int argc,char**argv){
  FILE*f=fopen(argv[1],"rb"); if(!f) return 1;
  fseek(f,0,SEEK_END); long sz=ftell(f); fseek(f,0,SEEK_SET);
  char*buf=(char*)malloc(sz+1); if(fread(buf,1,sz,f)!=(size_t)sz) return 1; fclose(f);
  int64_t s=0; char*p=buf,*end=buf+sz;
  while(p<end){ while(p<end && (*p==' '||*p=='\n'||*p=='\t'||*p=='\r')) p++; if(p>=end) break; char*e; long long v=strtoll(p,&e,10); s+=v; p=e; }
  printf("s=%lld\n",(long long)s); return 0;
}
