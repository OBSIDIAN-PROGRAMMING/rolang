#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){
    FILE*f=fopen("/tmp/importrace_data.csv","r");
    if(!f) return 1;
    char line[256]; long long tot=0, usum=0, rows=0;
    if(!fgets(line,sizeof line,f)) return 1;
    while(fgets(line,sizeof line,f)){
        char*c1=strchr(line,','); if(!c1) continue;
        char*c2=strchr(c1+1,','); if(!c2) continue;
        usum+=strtoll(c1+1,NULL,10);
        tot+=strtoll(c2+1,NULL,10);
        rows++;
    }
    fclose(f);
    printf("rows=%lld total=%lld avg2=%.2f\n", rows, tot, rows?(double)usum/(double)rows:0.0);
    return 0;
}
