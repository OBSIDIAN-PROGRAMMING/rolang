#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
int main(int argc,char**argv){
  int port=atoi(argv[1]);
  int ls=socket(AF_INET,SOCK_STREAM,0);
  int one=1; setsockopt(ls,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
  struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_addr.s_addr=htonl(INADDR_LOOPBACK); a.sin_port=htons(port);
  if(bind(ls,(struct sockaddr*)&a,sizeof a)!=0) return 1;
  if(listen(ls,4)!=0) return 1;
  int c=accept(ls,0,0); if(c<0) return 1;
  char buf[16384];
  for(;;){ ssize_t n=recv(c,buf,sizeof buf,0); if(n<=0) break; ssize_t off=0; while(off<n){ ssize_t w=send(c,buf+off,n-off,0); if(w<=0) return 1; off+=w; } }
  close(c); close(ls); return 0;
}
