#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef struct{ char*k; int64_t v; int used; } Ent;
static Ent*tab; static int64_t cap=1<<20;
static uint64_t h64(const char*s){ uint64_t h=1469598103934665603ULL; while(*s){ h^=(unsigned char)*s++; h*=1099511628211ULL; } return h; }
static void put(const char*k,int64_t v){ uint64_t i=h64(k)&(cap-1); while(tab[i].used && strcmp(tab[i].k,k)) i=(i+1)&(cap-1); if(!tab[i].used){ tab[i].k=strdup(k); tab[i].used=1;} tab[i].v=v; }
static int64_t get(const char*k){ uint64_t i=h64(k)&(cap-1); while(tab[i].used){ if(!strcmp(tab[i].k,k)) return tab[i].v; i=(i+1)&(cap-1);} return -1; }
int main(void){
  tab=calloc(cap,sizeof(Ent));
  char**keys=malloc(300000*sizeof(char*)); char buf[32];
  for(int64_t i=0;i<300000;i++){ snprintf(buf,sizeof buf,"key%lld",(long long)i); keys[i]=strdup(buf); }
  for(int64_t i=0;i<300000;i++) put(keys[i],i);
  int64_t s=0;
  for(int64_t i=0;i<300000;i++) s+=get(keys[i]);
  printf("s=%lld\n",(long long)s); return 0;
}
