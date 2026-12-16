#include <stdio.h>
#include <stdint.h>
#include <string.h>
int main(void){
  int64_t t=0,v=0;
  for(int64_t i=0;i<1000000;i++){
    unsigned char b[16];
    FILE*f=fopen("/dev/urandom","rb"); if(f){ if(fread(b,1,16,f)!=16) return 1; fclose(f);}
    b[6]=(b[6]&0x0f)|0x40; b[8]=(b[8]&0x3f)|0x80;
    char buf[40]; snprintf(buf,40,"%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]);
    if(buf[14]=='4') t++;
    char c=buf[19]; if(c=='8'||c=='9'||c=='a'||c=='b') v++;
    t+=strlen(buf);
  }
  printf("t=%lld v=%lld\n",(long long)t,(long long)v);
  return 0;
}
