#include <stdio.h>
#include <string.h>
int main(int argc,char**argv){
  const char*target=""; const char*env="staging"; int force=0;
  if(argc>2 && !strcmp(argv[1],"push")) target=argv[2];
  for(int i=3;i<argc;i++){
    if(!strcmp(argv[i],"--force")) force=1;
    else if(!strcmp(argv[i],"--env") && i+1<argc) env=argv[++i];
    else if(!strncmp(argv[i],"--env=",6)) env=argv[i]+6;
  }
  printf("%s %s %s\n", target, env, force?"true":"false");
  return 0;
}
