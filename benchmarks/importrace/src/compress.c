
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <zlib.h>
static const char B64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static char* b64enc(const unsigned char*in,size_t n){
  char*out=malloc(((n+2)/3)*4+1); size_t o=0;
  for(size_t i=0;i<n;i+=3){
    int rem=n-i>3?3:(int)(n-i);
    unsigned v=in[i]<<16; if(rem>1)v|=in[i+1]<<8; if(rem>2)v|=in[i+2];
    out[o++]=B64[(v>>18)&63]; out[o++]=B64[(v>>12)&63];
    out[o++]=rem>1?B64[(v>>6)&63]:'='; out[o++]=rem>2?B64[v&63]:'=';
  }
  out[o]=0; return out;
}
static int b64val(char c){
  if(c>='A'&&c<='Z')return c-'A'; if(c>='a'&&c<='z')return c-'a'+26;
  if(c>='0'&&c<='9')return c-'0'+52; if(c=='+')return 62; if(c=='/')return 63; return -1;
}
static unsigned char* b64dec(const char*in,size_t*outn){
  size_t n=strlen(in); unsigned char*out=malloc((n/4)*3+3); size_t o=0;
  for(size_t i=0;i<n;i+=4){
    int a=b64val(in[i]),b=b64val(in[i+1]);
    int c=in[i+2]=='='?-1:b64val(in[i+2]);
    int d=in[i+3]=='='?-1:b64val(in[i+3]);
    unsigned v=(a<<18)|(b<<12)|((c<0?0:c)<<6)|(d<0?0:d);
    out[o++]=(v>>16)&255; if(c>=0)out[o++]=(v>>8)&255; if(d>=0)out[o++]=(v)&255;
  }
  *outn=o; return out;
}
int main(void){
  const char*pat="hello hello hello, compressible world! ";
  char msg[8192]; msg[0]=0;
  for(int i=0;i<200;i++) strcat(msg,pat);
  uLong mlen=strlen(msg);
  uLongf cap=compressBound(mlen); unsigned char*packed=malloc(cap);
  unsigned char*out=malloc(mlen+64);
  int64_t ok=0,t=0;
  for(int64_t i=0;i<8000;i++){
    uLongf plen=cap; compress2(packed,&plen,(const unsigned char*)msg,mlen,6);
    char*enc=b64enc(packed,plen);
    size_t rawlen=0; unsigned char*raw=b64dec(enc,&rawlen); free(enc);
    uLongf olen=mlen+64; uncompress(out,&olen,raw,rawlen); free(raw); t+=(int64_t)olen;
    if(olen==mlen && !memcmp(out,msg,mlen)) ok++;
  }
  printf("ok=%lld t=%lld\n",(long long)ok,(long long)t); return 0;
}
