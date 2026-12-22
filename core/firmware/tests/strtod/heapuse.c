// What the C library's strtod keeps on the heap (run.sh): every block it asks for, over
// edge cases and random strings of up to 31 characters. It frees none of them.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <reent.h>
static unsigned long total,count,biggest; static long snapi[32]; static unsigned long snapt[32],snapc[32]; static int nsnap;
void *__real__malloc_r(struct _reent *,size_t);
void *__real__calloc_r(struct _reent *,size_t,size_t);
void *__wrap__malloc_r(struct _reent *r,size_t n){ total+=n;count++; if(n>biggest)biggest=n; return __real__malloc_r(r,n);}
void *__wrap__calloc_r(struct _reent *r,size_t a,size_t b){ total+=a*b;count++; if(a*b>biggest)biggest=a*b; return __real__calloc_r(r,a,b);}
static unsigned long seed=12345;
static unsigned rnd(void){ seed=seed*1103515245+12345; return (seed>>16)&0x7fff; }
static void try(const char *s){ char *e; volatile double d=strtod(s,&e); (void)d; }
int main(void){
  char b[40];
  const char *fixed[]={"0","1","1e308","1e309","1e-324","2.4703282292062328e-324","4.9406564584124654e-324",
   "2.2250738585072011e-308","2.2250738585072012e-308","1.7976931348623157e308","1.7976931348623158e308",
   "9999999999999999999999999999999","0.000000000000000000000000000001","1e-999","1e999",
   "123456789012345678901234567e-99","123456789012345678901234567e99","0x1.fffffffffffffp1023","nan","inf",
   "4.9406564584124654e-32","9007199254740993","9007199254740992.5",0};
  for(int i=0;fixed[i];i++) try(fixed[i]);
  unsigned long after_fixed=total;
  for(long it=0;it<300000;it++){
    int len=1+rnd()%31; int p=0;
    int nd=len - (rnd()%6);
    if(nd<1)nd=1;
    if(rnd()%2) b[p++]='-';
    for(int i=0;i<nd && p<len;i++){ if(i==rnd()%(nd+1)&&p<len-1) b[p++]='.'; b[p++]='0'+rnd()%10; }
    if(p<len-1){ b[p++]='e'; if(rnd()%2) b[p++]='-'; int ex=rnd()%(rnd()%2?400:1000); p+=snprintf(b+p,sizeof(b)-p,"%d",ex); }
    if(p>31)p=31; b[p]=0;
    try(b);
    if((it&(it-1))==0 && it>1000 && nsnap<32){ snapi[nsnap]=it; snapt[nsnap]=total; snapc[nsnap++]=count; }
  }
  unsigned long fin=total,finc=count,finb=biggest;
  for(int i=0;i<nsnap;i++) printf("%ld: %lu bytes %lu blocks\n",snapi[i],snapt[i],snapc[i]);
  total=fin;count=finc;biggest=finb;
  printf("fixed: %lu bytes; after 300000 random: %lu bytes in %lu blocks, largest %lu\n",after_fixed,total,count,biggest);
  return 0;
}
