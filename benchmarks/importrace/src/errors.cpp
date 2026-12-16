#include <stdio.h>
#include <stdint.h>
int main(void){
  for(int64_t i=0;i<200000;i++) fprintf(stderr,"error[file]: bad %lld %lld\n",(long long)i,(long long)i);
  return 0;
}
