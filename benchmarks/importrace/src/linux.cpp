#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>
static int64_t spawn2(char*const argv[]){
  fflush(stdout); pid_t pid=fork();
  if(pid==0){ execvp(argv[0],argv); _exit(127); }
  int st; while(waitpid(pid,&st,0)<0) if(errno!=EINTR) return 127;
  return WIFEXITED(st)?WEXITSTATUS(st):127;
}
int main(void){
  char*a[]={"/bin/true",0}; int64_t s=0;
  for(int i=0;i<500;i++) s+=spawn2(a);
  printf("s=%lld\n",(long long)s); return 0;
}
