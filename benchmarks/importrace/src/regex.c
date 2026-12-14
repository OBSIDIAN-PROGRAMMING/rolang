#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <regex.h>
#include <stdlib.h>
int main(void){
  char text[8192]; text[0]=0;
  for(int i=0;i<150;i++) strcat(text,"abc123def456ghi789jkl012");
  regex_t re; regcomp(&re,"[0-9]+",REG_EXTENDED);
  int64_t total=0,lens=0; size_t tlen=strlen(text);
  for(int64_t it=0;it<3000;it++){
    const char*p=text; const char*end=text+tlen;
    while(p<end){
      regmatch_t m[1];
      if(regexec(&re,p,1,m,0)!=0) break;
      char *hit = strndup(text + (p - text) + m[0].rm_so, (size_t)(m[0].rm_eo - m[0].rm_so));
      total++; lens += (int64_t)strlen(hit); free(hit);
      p += m[0].rm_eo ? m[0].rm_eo : 1;
    }
  }
  printf("total=%lld lens=%lld\n",(long long)total,(long long)lens); return 0;
}
