
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static const char *HEAD="<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<style>\n";
static const char *CSS="#title { color: #e07a2f; }\n#btn { background: #2f7de0; color: #fff; }\n";
static const char *MID1="</style>\n</head>\n<body>\n";
static const char *HTML="<h1 id=\"title\">Hello from RoLang</h1>\n<button id=\"btn\">Click me</button>\n<p id=\"msg\">not clicked yet</p>\n";
static const char *MID2="</script>\n</body>\n</html>\n";
static const char *JS="document.getElementById(\"btn\").addEventListener(\"click\", () => {\n    document.getElementById(\"msg\").textContent = \"clicked!\";\n});\n";
int main(void){
  const char*parts[]={HEAD,CSS,MID1,HTML,"<script>\n",JS,MID2};
  size_t total=0; for(int i=0;i<7;i++) total+=strlen(parts[i]);
  char**pages=malloc(100000*sizeof(char*)); char*buf=malloc(total+1);
  for(int64_t it=0;it<100000;it++){
    char*p=buf; for(int i=0;i<7;i++){ size_t l=strlen(parts[i]); memcpy(p,parts[i],l); p+=l; } *p=0;
    pages[it]=strdup(buf);
  }
  int64_t t=0; for(int64_t i=0;i<100000;i++) t+=strlen(pages[i]);
  printf("t=%lld\n",(long long)t); return 0;
}
