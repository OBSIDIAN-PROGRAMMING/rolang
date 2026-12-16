#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int contains(const char*h,const char*n){ return strstr(h,n)!=NULL; }
int main(void){
    FILE*f=popen("nmap -p 22,80,443 --open -T4 127.0.0.1 2>/dev/null","r");
    if(!f) return 1;
    static char buf[65536]; size_t len=fread(buf,1,sizeof buf-1,f); buf[len]=0; pclose(f);
    printf("p22=%s p80=%s p443=%s len=%s\n",
        contains(buf,"22/tcp")?"true":"false",
        contains(buf,"80/tcp")?"true":"false",
        contains(buf,"443/tcp")?"true":"false",
        len>0?"true":"false");
    return 0;
}
