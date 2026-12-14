#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
static const char *BODYHDR = "HTTP/1.1 200 OK\r\nContent-Length: 3600\r\nContent-Type: text/plain\r\n\r\n";
int main(int argc,char**argv){
  int port=atoi(argv[1]);
  int ls=socket(AF_INET,SOCK_STREAM,0);
  int one=1; setsockopt(ls,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
  struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_addr.s_addr=htonl(INADDR_LOOPBACK); a.sin_port=htons((unsigned short)port);
  if(bind(ls,(struct sockaddr*)&a,sizeof a)!=0) return 1;
  if(listen(ls,16)!=0) return 1;
  char body[3601]; body[0]=0;
  for(int i=0;i<200;i++) strcat(body,"hello-rolang-http!");
  char resp[8192]; int rhlen=snprintf(resp,sizeof resp,"%s",BODYHDR); memcpy(resp+rhlen,body,3600);
  int total=rhlen+3600;
  for(;;){
    int c=accept(ls,0,0); if(c<0) continue;
    char buf[16384]; size_t have=0;
    int done=0;
    while(!done){
      // read one request: headers end at \r\n\r\n (requests have no body here)
      while(!strstr(buf,"\r\n\r\n")){
        ssize_t n=recv(c,buf+have,sizeof buf-1-have,0);
        if(n<=0){ done=1; break; }
        have+=(size_t)n; buf[have]=0;
      }
      if(done) break;
      const char*he=strstr(buf,"\r\n\r\n");
      size_t used=(size_t)(he+4-buf);
      // respond (handle pipelined remainder by memmove)
      ssize_t off=0; while(off<total){ ssize_t w=send(c,resp+off,(size_t)(total-off),0); if(w<=0){done=1;break;} off+=w; }
      if(done) break;
      memmove(buf,buf+used,have-used); have-=used; buf[have]=0;
    }
    close(c);
  }
  return 0;
}
