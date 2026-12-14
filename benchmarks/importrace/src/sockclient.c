#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
int main(int argc,char**argv){
  int port=atoi(argv[1]);
  int s=socket(AF_INET,SOCK_STREAM,0);
  struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_addr.s_addr=htonl(INADDR_LOOPBACK); a.sin_port=htons(port);
  int ok=0;
  for(int i=0;i<200;i++){ if(connect(s,(struct sockaddr*)&a,sizeof a)==0){ ok=1; break; } usleep(20000); }
  if(!ok) return 1;
  const int frames=20000, flen=8;
  char frame[8]="ping0000";
  char buf[16384]; long total=0;
  for(int i=0;i<frames;i++){
    frame[4]='0'+(i/1000)%10; frame[5]='0'+(i/100)%10; frame[6]='0'+(i/10)%10; frame[7]='0'+i%10;
    ssize_t off=0; while(off<flen){ ssize_t w=send(s,frame+off,flen-off,0); if(w<=0) return 1; off+=w; }
    int got=0; while(got<flen){ ssize_t n=recv(s,buf,(size_t)(flen-got),0); if(n<=0) return 1; got+=n; }
    total+=flen;
  }
  shutdown(s,SHUT_WR);
  close(s);
  printf("bytes=%ld\n", total);
  return 0;
}
