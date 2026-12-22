# Hard cases for compare.c: decimal strings of up to 31 characters next to the half way
# points between doubles and between floats, short exact half way points, and limits.
import random,struct,sys
from fractions import Fraction as F
from decimal import Decimal,getcontext
getcontext().prec=60
random.seed(7)
out=set()
def add(s):
    if len(s)<=31: out.add(s)
def dec(fr,digits):
    return format(Decimal(fr.numerator)/Decimal(fr.denominator),'.%de'%(digits-1))
for it in range(60000):
    if random.random()<0.5:
        bits=random.getrandbits(64)&0x7fefffffffffffff
        if bits==0: continue
        m=F(struct.unpack('<d',struct.pack('<Q',bits))[0])
        mid=(m+F(struct.unpack('<d',struct.pack('<Q',bits+1))[0]))/2
    else:
        bits=random.getrandbits(32)&0x7f7fffff
        m=F(struct.unpack('<f',struct.pack('<I',bits))[0])
        mid=(m+F(struct.unpack('<f',struct.pack('<I',bits+1))[0]))/2
    for nd in (9,12,15,16,17,18,19,20,25,26):
        s=dec(mid,nd); add(s); add('-'+s)
        mant,ex=s.split('e'); add(mant.replace('.','')[:nd]+'e'+str(int(ex)-nd+1))
for k in range(1,2000):
    for e in range(-60,80):
        v=F(2**53+2*k+1)*F(2)**(e-1) if e>=1 else F(2**53+2*k+1)/F(2)**(1-e)
        d=Decimal(v.numerator)/Decimal(v.denominator)
        add(format(d,'f') if e>=1 else format(d.normalize(),'e'))
for s in ['2.2250738585072011e-308','2.2250738585072012e-308','2.2250738585072014e-308','4.9406564584124654e-324',
          '2.4703282292062327e-324','2.4703282292062328e-324','1.7976931348623157e308','1.7976931348623158e308',
          '3.4028235677973366e38','3.4028234663852886e38','1.1754943508222875e-38','1.401298464324817e-45',
          '7.006492321624085e-46','7.0064923216240862e-46']:
    add(s); add('-'+s)
open(sys.argv[1],'w').write('\n'.join(sorted(out))+'\n')
print(len(out),'cases')
