#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <openssl/evp.h>
int main(void){
  const char*chunk="0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  int64_t t=0; unsigned char md[32]; char hx[65];
  unsigned char*hexd="0123456789abcdef";
  for(int64_t i=0;i<6000;i++){
    EVP_MD_CTX*c=EVP_MD_CTX_new(); EVP_DigestInit_ex(c,EVP_sha256(),0);
    for(int j=0;j<200;j++) EVP_DigestUpdate(c,chunk,strlen(chunk));
    unsigned int ml; EVP_DigestFinal_ex(c,md,&ml); EVP_MD_CTX_free(c);
    for(int k=0;k<32;k++){ hx[2*k]=hexd[md[k]>>4]; hx[2*k+1]=hexd[md[k]&15]; }
    t+=64+(unsigned char)hx[0];
  }
  printf("t=%lld\n",(long long)t); return 0;
}
