// NEOStrToD against the C library's strtod (run.sh): the cases file, then random strings.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "interface/strtod.h"
static unsigned long long seed=88172645463325252ull;
static unsigned rnd(void){ seed^=seed<<13; seed^=seed>>7; seed^=seed<<17; return (unsigned)(seed>>11); }
static long fails,tests,subdiff,dbl;
static void check(const char *s){
  char *e1,*e2; union{double d;uint64_t u;} a,b;
  a.d=strtod(s,&e1); b.d=NEOStrToD(s,&e2); tests++;
  union{float f;uint32_t u;} fa,fb; fa.f=(float)a.d; fb.f=(float)b.d;
  int tiny=((a.u>>52)&0x7ff)==0 && ((b.u>>52)&0x7ff)==0;   /* both subnormal or zero */
  if(a.u!=b.u && tiny && fa.u==fb.u && e1==e2){ subdiff++; return; }
  if(a.u!=b.u && e1==e2 && fa.u==fb.u){ dbl++; if(dbl<=3) printf("double only [%s]\n",s); return; }
  if(a.u!=b.u || e1!=e2 || fa.u!=fb.u){ if(fails<40) printf("DIFF [%s] lib %016llx +%d mine %016llx +%d\n",s,(unsigned long long)a.u,(int)(e1-s),(unsigned long long)b.u,(int)(e2-s)); fails++; }
}
int main(int argc,char **argv){
  char b[64];
  /* lines from stdin first */
  if(argc>1){ FILE *f=fopen(argv[1],"r"); while(fgets(b,sizeof b,f)){ b[strcspn(b,"\n")]=0; check(b);} fclose(f); }
  printf("file: %ld tests %ld fails %ld double-only\n",tests,fails,dbl);
  static const char *alpha[]={"0123456789","0123456789.eE+-","0123456789abcdefABCDEF.pPxX+-","infINFtyaNn( )0x9fF.+- \t"," \t\n\v\f\r+-.0123456789eExXpPiInNfFaA()"};
  int na=5;
  long N=argc>2?atol(argv[2]):1000000;
  for(long it=0;it<N;it++){
    const char *al=alpha[rnd()%na]; int L=strlen(al);
    int len=1+rnd()%31; int p=0;
    int mode=rnd()%8;
    if(mode==0){ /* structured decimal */
      if(rnd()%2)b[p++]='-';
      int nd=1+rnd()%20; int dot=rnd()%(nd+1);
      for(int i=0;i<nd;i++){ if(i==dot&&rnd()%2)b[p++]='.'; b[p++]='0'+rnd()%10; }
      b[p++]='e'; if(rnd()%2)b[p++]='-';
      p+=sprintf(b+p,"%u",rnd()%400);
    } else if(mode==1){ /* structured hex */
      if(rnd()%2)b[p++]='-'; b[p++]='0'; b[p++]='x';
      int nd=1+rnd()%18; int dot=rnd()%(nd+1);
      for(int i=0;i<nd;i++){ if(i==dot&&rnd()%2)b[p++]='.'; b[p++]="0123456789abcdef"[rnd()%16]; }
      b[p++]='p'; if(rnd()%2)b[p++]='-';
      p+=sprintf(b+p,"%u",rnd()%1200);
    } else {
      for(int i=0;i<len;i++) b[p++]=al[rnd()%L];
    }
    if(p>31)p=31; b[p]=0;
    check(b);
  }
  printf("double-only differences (same float, same end) %ld\n",dbl);printf("total %ld tests %ld fails, %ld subnormal-only double differences (same float)\n",tests,fails,subdiff);
  return 0;
}
