// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      strtod.c
//      Purpose :   String to double without the heap, giving what the C library's
//                  strtod gives.
//
// ***************************************************************************************
// ***************************************************************************************
//
//      The C library's strtod (David Gay's) keeps its big numbers on the heap, and keeps
//      them: some 6 to 7 KB once enough different numbers have been converted, and if the
//      heap is short then, it returns infinity. This one works in two fixed numbers of
//      1,408 bits. It follows the library's parsing step by step (white space, sign,
//      "inf", "infinity", "nan", "nan(...)", hexadecimal with "p", where the end pointer
//      is left) and rounds the exact value to nearest, ties to even, with gradual
//      underflow, which is what the library's result is. It was compared with the
//      library's own strtod (same library build, under an emulated CPU) on many millions
//      of strings of up to 31 characters, the longest the firmware passes.
//
//      The value is N / D exactly (N, D whole numbers). Shifting one of them gives a
//      quotient Q of 56 or 57 bits; the remainder is the sticky bit.
//
// ***************************************************************************************

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "interface/strtod.h"

#define BW      44                                                              // Words of a big number

typedef struct {
    uint32_t w[BW];
    int n;                                                                      // Words in use
} BIG;

extern uint32_t dspNameStore[];                                                  // The file name buffers
#define bigN (((BIG *)dspNameStore)[0])                                         // (dispatch.cpp): a name lasts
#define bigD (((BIG *)dspNameStore)[1])                                         // for its call only, this for
_Static_assert(2 * sizeof(BIG) <= 512,"the name buffers hold both");             // a maths call

static void _bigSet(BIG *a,uint32_t v) {
    a->w[0] = v;a->n = 1;
}

static void _bigMulAdd(BIG *a,uint32_t m,uint32_t add) {                        // a = a * m + add
    uint64_t c = add;
    for (int i = 0;i < a->n;i++) {
        c += (uint64_t)a->w[i] * m;
        a->w[i] = (uint32_t)c;c >>= 32;
    }
    if (c != 0 && a->n < BW) a->w[a->n++] = (uint32_t)c;
}

static int _bigBits(const BIG *a) {                                             // Bit length
    int n = a->n;
    while (n > 0 && a->w[n-1] == 0) n--;
    if (n == 0) return 0;
    return 32 * (n-1) + 32 - __builtin_clz(a->w[n-1]);
}

static void _bigShiftLeft(BIG *a,int s) {
    int ws = s >> 5,bs = s & 31;
    int n = a->n + ws + 1;
    if (n > BW) n = BW;                                                         // (never: see the sizes below)
    for (int i = n-1;i >= 0;i--) {
        int j = i - ws;
        uint32_t hi = (j >= 0 && j < a->n) ? a->w[j] : 0;
        uint32_t lo = (bs != 0 && j-1 >= 0 && j-1 < a->n) ? a->w[j-1] : 0;
        a->w[i] = (bs != 0) ? (hi << bs) | (lo >> (32-bs)) : hi;
    }
    a->n = n;
    while (a->n > 1 && a->w[a->n-1] == 0) a->n--;
}

static void _bigPow10(BIG *a,int e) {                                           // a = a * 10^e
    while (e >= 9) { _bigMulAdd(a,1000000000u,0);e -= 9; }
    static const uint32_t p10[9] = { 1,10,100,1000,10000,100000,1000000,10000000,100000000 };
    if (e > 0) _bigMulAdd(a,p10[e],0);
}

static int _bigCompare(const BIG *a,const BIG *b) {
    int n = (a->n > b->n) ? a->n : b->n;
    for (int i = n-1;i >= 0;i--) {
        uint32_t x = (i < a->n) ? a->w[i] : 0,y = (i < b->n) ? b->w[i] : 0;
        if (x != y) return (x > y) ? 1 : -1;
    }
    return 0;
}

static void _bigSub(BIG *a,const BIG *b) {                                      // a -= b, a >= b
    uint32_t borrow = 0;
    for (int i = 0;i < a->n;i++) {
        uint32_t y = (i < b->n) ? b->w[i] : 0;
        uint64_t d = (uint64_t)a->w[i] - y - borrow;
        a->w[i] = (uint32_t)d;borrow = (d >> 32) & 1;
    }
    while (a->n > 1 && a->w[a->n-1] == 0) a->n--;
}

static void _bigShiftRight1(BIG *a) {
    for (int i = 0;i < a->n;i++) {
        a->w[i] = (a->w[i] >> 1) | ((i+1 < a->n) ? (a->w[i+1] << 31) : 0);
    }
    while (a->n > 1 && a->w[a->n-1] == 0) a->n--;
}

static bool _bigIsZero(const BIG *a) {
    for (int i = 0;i < a->n;i++) if (a->w[i] != 0) return false;
    return true;
}

typedef union { double d; uint64_t u; } DBITS;

//
//      bigN * 2^e2 / bigD (bigN not zero), to nearest, ties to even, gradual underflow.
//      Sizes: N <= 10^31 * 10^310 (1,133 bits) or 10^31 * 2^(56+1,200) (1,360 bits) after
//      the shift; D << 57 <= 1,257 bits. 44 words are 1,408 bits.
//
static uint64_t _round(int e2) {
    int shift = 56 - (_bigBits(&bigN) - _bigBits(&bigD));                    // Q = N*2^shift/D has 56..57 bits
    if (shift > 0) _bigShiftLeft(&bigN,shift); else if (shift < 0) _bigShiftLeft(&bigD,-shift);
    _bigShiftLeft(&bigD,57);
    uint64_t q = 0;
    for (int i = 57;i >= 0;i--) {                                               // Long division, 58 bits
        if (_bigCompare(&bigN,&bigD) >= 0) { _bigSub(&bigN,&bigD);q |= (uint64_t)1 << i; }
        _bigShiftRight1(&bigD);
    }
    bool sticky = !_bigIsZero(&bigN);
    int qbits = 64 - __builtin_clzll(q);
    int ex = qbits - 1 - shift + e2;                                            // value in [2^ex,2^(ex+1))
    if (ex > 1023) return 0x7FF0000000000000ull;                                // Overflow: infinity
    int p = (ex >= -1022) ? 53 : 53 - (-1022 - ex);                             // Bits kept
    if (p < 0) return 0;                                                        // Below half the smallest
    int drop = qbits - p;                                                       // (3 .. 58)
    uint64_t mant = (drop < 64) ? q >> drop : 0;
    bool half = (q >> (drop-1)) & 1;
    bool rest = sticky || (drop >= 2 && (q & (((uint64_t)1 << (drop-1)) - 1)) != 0);
    if (half && (rest || (mant & 1))) mant++;
    if (ex >= -1022) {                                                          // Normal
        if (mant >> 53) { mant >>= 1;ex++; }
        if (ex > 1023) return 0x7FF0000000000000ull;
        return ((uint64_t)(ex + 1023) << 52) | (mant & 0x000FFFFFFFFFFFFFull);
    }
    return mant;                                                                // Subnormal (2^52: the smallest normal)
}

static int _hexDigit(int c) {                                                   // 0x10..0x1F as the library's table
    if (c >= '0' && c <= '9') return c - '0' + 0x10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 0x1A;
    if (c >= 'A' && c <= 'F') return c - 'A' + 0x1A;
    return 0;
}

static int _match(const char **sp,const char *t) {                              // As the library's match()
    const char *s = *sp;
    int c,d;
    while ((d = *t++) != 0) {
        if ((c = *++s) >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != d) return 0;
    }
    *sp = s + 1;
    return 1;
}

//
//      nan(...): the library's hexnan, for a 52 bit payload in two words.
//
static bool _hexNaN(const char **sp,uint32_t *x0) {
    uint32_t c,h,*x,*x1,*xe;
    const char *s;
    int havedig,hd0,i;
    x = x0 + 2;
    *--x = 0;
    x1 = xe = x;
    havedig = hd0 = i = 0;
    s = *sp;
    while ((c = *(const unsigned char *)(s+1)) != 0 && c <= ' ') ++s;
    if (s[1] == '0' && (s[2] == 'x' || s[2] == 'X') && *(const unsigned char *)(s+3) > ' ') s += 2;
    while ((c = *(const unsigned char *)++s) != 0) {
        if ((h = _hexDigit(c)) == 0) {
            if (c <= ' ') {
                if (hd0 < havedig) {
                    if (x < x1 && i < 8) {                                      // L_shift
                        int n = (8 - i) << 2;
                        uint32_t *y = x;
                        do {
                            y[0] = y[0] | (y[1] << (32 - n)) ;
                            y[1] >>= n;
                        } while (++y < x1);
                    }
                    if (x <= x0) { i = 8;continue; }
                    hd0 = havedig;
                    *--x = 0;
                    x1 = x;
                    i = 0;
                }
                while (*(const unsigned char *)(s+1) <= ' ' && s[1] != 0) ++s;
                if (s[1] == '0' && (s[2] == 'x' || s[2] == 'X') && *(const unsigned char *)(s+3) > ' ') s += 2;
                continue;
            }
            if (c == ')') { *sp = s + 1;break; }                                // (also "()": the end moves)
            return false;
        }
        havedig++;
        if (++i > 8) {
            if (x <= x0) continue;
            i = 1;
            *--x = 0;
        }
        *x = (*x << 4) | (h & 0xF);
    }
    if (!havedig) return false;
    if (x < x1 && i < 8) {
        int n = (8 - i) << 2;
        uint32_t *y = x;
        do {
            y[0] = y[0] | (y[1] << (32 - n));
            y[1] >>= n;
        } while (++y < x1);
    }
    if (x > x0) {
        x1 = x0;
        do *x1++ = *x++; while (x <= xe);
        do *x1++ = 0; while (x1 <= xe);
    } else {
        *xe &= 0xFFFFFFFFu >> (32 - 20);                                        // 52 bits: 20 in the high word
    }
    for (x1 = xe;;--x1) {
        if (*x1 != 0) break;
        if (x1 == x0) { *x1 = 1;break; }
    }
    return true;
}

//
//      The bits of a hexadecimal number to a double, as the library's gethex rounds them.
//      It rounds to nearest, ties to even, except that a bit just below the rounding bit
//      is not seen when the bits are cut to 53 (the library checks the bits below that
//      one only): 0x1.00000000000018p0, which is above half way, rounds down. That is
//      kept, so that a program gets the same number as before.
//
static bool _bigBit(const BIG *a,int k) {
    return (k >> 5) < a->n && ((a->w[k >> 5] >> (k & 31)) & 1);
}

static bool _bigAnyBelow(const BIG *a,int k) {                                  // Any of bits 0..k-1 set
    for (int i = 0;i < k;i++) if (_bigBit(a,i)) return true;
    return false;
}

static void _bigShiftRight(BIG *a,int n) {
    while (n-- > 0) _bigShiftRight1(a);
}

static int _hexRound(long e,uint64_t *bits) {
    const int nbits0 = 53,emin = 1-1023-53+1,emax = 2046-1023-53+1;
    int nbits = nbits0,lostbits = 0,n = _bigBits(&bigN),k;
    bool denormal = false;
    if (e > 4000) { *bits = 0x7FF0000000000000ull;return 1; }                  // (saturated exponents)
    if (e < -4000) { *bits = 0;return 0; }
    if (n > nbits) {
        n -= nbits;
        if (_bigAnyBelow(&bigN,n)) {
            lostbits = 1;
            k = n - 1;
            if (_bigBit(&bigN,k)) {
                lostbits = 2;
                if (k > 1 && _bigAnyBelow(&bigN,k-1)) lostbits = 3;
            }
        }
        _bigShiftRight(&bigN,n);
        e += n;
    } else if (n < nbits) {
        _bigShiftLeft(&bigN,nbits - n);
        e -= nbits - n;
    }
    if (e > emax) { *bits = 0x7FF0000000000000ull;return 1; }
    if (e < emin) {
        denormal = true;
        n = emin - e;
        if (n >= nbits) {
            if (n == nbits && (n < 2 || _bigAnyBelow(&bigN,n-1))) { *bits = 1;return 1; }
            *bits = 0;return 0;
        }
        k = n - 1;
        if (lostbits) lostbits = 1;
        else if (k > 0) lostbits = _bigAnyBelow(&bigN,k);
        if (_bigBit(&bigN,k)) lostbits |= 2;
        nbits -= n;
        _bigShiftRight(&bigN,n);
        e = emin;
    }
    uint64_t m = ((uint64_t)(bigN.n > 1 ? bigN.w[1] : 0) << 32) | bigN.w[0];
    if (lostbits && (lostbits & 2) && ((lostbits & 1) | (m & 1))) {
        m++;
        if (denormal) {
            if (nbits == nbits0 - 1 && (m >> nbits) & 1) denormal = false;    // Up to the smallest normal
        } else if (m >> nbits0) {
            m >>= 1;
            if (++e > emax) { *bits = 0x7FF0000000000000ull;return 1; }
        }
    }
    if (denormal) { *bits = m;return (m != 0); }
    if (m >> 52 == 0) { *bits = m;return 1; }                                   // (from a denormal, rounded up)
    *bits = ((uint64_t)(e + 0x3FF + 52) << 52) | (m & 0x000FFFFFFFFFFFFFull);
    return 1;
}

//
//      Hexadecimal, after "0x": the library's gethex. Returns -1 for no number, 0 for
//      zero, 1 with the value's bits.
//
static int _hex(const char **sp,int sign,uint64_t *bits) {
    const char *s0,*s,*s1,*decpt = NULL;
    int havedig = 0,zret = 0,big = 0;
    long e = 0,e1;
    s0 = *sp + 2;
    while (s0[havedig] == '0') havedig++;
    s0 += havedig;
    s = s0;
    if (!_hexDigit((unsigned char)*s)) {
        zret = 1;
        if (*s != '.') goto pcheck;
        decpt = ++s;
        if (!_hexDigit((unsigned char)*s)) goto pcheck;
        while (*s == '0') s++;
        if (_hexDigit((unsigned char)*s)) zret = 0;
        havedig = 1;
        s0 = s;
    }
    while (_hexDigit((unsigned char)*s)) s++;
    if (*s == '.' && decpt == NULL) {
        decpt = ++s;
        while (_hexDigit((unsigned char)*s)) s++;
    }
    if (decpt != NULL) e = -(((long)(s - decpt)) << 2);
pcheck:
    s1 = s;
    if (*s == 'p' || *s == 'P') {
        int esign = 0,n;
        switch (*++s) {
            case '-': esign = 1;  /* fall through */
            case '+': s++;
        }
        if ((n = _hexDigit((unsigned char)*s)) == 0 || n > 0x19) {
            s = s1;
        } else {
            e1 = n - 0x10;
            while ((n = _hexDigit((unsigned char)*++s)) != 0 && n <= 0x19) {
                if (e1 & 0xF8000000) big = 1;
                e1 = 10 * e1 + n - 0x10;
            }
            if (esign) e1 = -e1;
            e += e1;
            if (big) e = esign ? -100000 : 100000;
        }
    }
    *sp = s;
    if (zret) return havedig ? 0 : -1;
    _bigSet(&bigN,0);                                                           // The digits, without the point
    for (const char *p = s0;p < s1;p++) {
        if (*p != '.') {
            if (_bigBits(&bigN) > 1300) { e += 4;continue; }                  // (never: 31 characters)
            _bigMulAdd(&bigN,16,_hexDigit((unsigned char)*p) & 0xF);
        }
    }
    return _hexRound(e,bits);
}

double NEOStrToD(const char *s00,char **se) {
    const char *s = s00,*s0;
    int sign = 0,nz0 = 0,nz = 0,nd = 0,nf = 0,c,e = 0,esign,decpt = 0;
    DBITS rv;
    rv.u = 0;
    for (;;s++) {                                                               // White space and sign
        switch (*s) {
            case '-':
                sign = 1;  /* fall through */
            case '+':
                if (*++s == '\0') goto ret0;
                goto break2;
            case 0:
                goto ret0;
            case '\t': case '\n': case '\v': case '\f': case '\r': case ' ':
                continue;
            default:
                goto break2;
        }
    }
break2:
    if (*s == '0') {
        if (s[1] == 'x' || s[1] == 'X') {
            uint64_t bits = 0;
            const char *zero = s;
            int r = _hex(&s,sign,&bits);
            if (r < 0) { s = zero + 1;sign = 0; }                                // "0x" and no digits: the 0
            else rv.u = bits;
            goto ret;
        }
        nz0 = 1;
        while (*++s == '0') ;
        if (!*s) goto ret;
    }
    s0 = s;
    const char *digits = s;                                                     // First significant digit run
    for (nd = nf = 0;(c = *s) >= '0' && c <= '9';nd++,s++) ;
    if (c == '.') {
        decpt = 1;
        c = *++s;
        if (!nd) {
            for (;c == '0';c = *++s) nz++;
            if (c > '0' && c <= '9') {
                s0 = s;digits = s;
                nf += nz;nz = 0;
                goto have_dig;
            }
            goto dig_done;
        }
        for (;c >= '0' && c <= '9';c = *++s) {
have_dig:
            nz++;
            if (c != '0') {                                                     // (the library's counting)
                nf += nz;nd += nz;nz = 0;
            }
        }
    }
dig_done:
    (void)s0;
    if (c == 'e' || c == 'E') {
        if (!nd && !nz && !nz0) goto ret0;
        const char *sE = s;
        esign = 0;
        switch (c = *++s) {
            case '-': esign = 1;  /* fall through */
            case '+': c = *++s;
        }
        if (c >= '0' && c <= '9') {
            while (c == '0') c = *++s;
            if (c > '0' && c <= '9') {
                long L = c - '0';
                const char *s1 = s;
                while ((c = *++s) >= '0' && c <= '9') {
                    if (L < 100000000) L = 10 * L + c - '0';
                }
                if (s - s1 > 8 || L > 19999) e = 19999; else e = (int)L;
                if (esign) e = -e;
            } else e = 0;
        } else s = sE;
    }
    if (!nd) {
        if (!nz && !nz0) {
            if (!decpt) switch (c) {                                            // (not ".inf")
                case 'i': case 'I':
                    if (_match(&s,"nf")) {
                        --s;
                        if (!_match(&s,"inity")) ++s;
                        rv.u = 0x7FF0000000000000ull;
                        goto ret;
                    }
                    break;
                case 'n': case 'N':
                    if (_match(&s,"an")) {
                        uint32_t bits[2];
                        if (*s == '(' && _hexNaN(&s,bits)) {
                            rv.u = ((uint64_t)(0x7FF00000u | bits[1]) << 32) | bits[0];
                        } else {
                            rv.u = 0x7FF8000000000000ull;
                        }
                        goto ret;
                    }
                    break;
            }
ret0:
            s = s00;
            sign = 0;
        }
        goto ret;
    }
    {                                                                           // The digits: value = D * 10^(e-nf)
        int sig = 0,e10;
        _bigSet(&bigN,0);
        for (const char *p = digits;sig < nd;p++) {
            if (*p == '.') continue;
            _bigMulAdd(&bigN,10,*p - '0');
            sig++;
        }
        e10 = e - nf;
        if (_bigIsZero(&bigN)) goto ret;
        if (nd + e10 > 310) { rv.u = 0x7FF0000000000000ull;goto ret; }        // >= 10^310: infinity
        if (nd + e10 < -330) goto ret;                                          // < 10^-330: zero
        _bigSet(&bigD,1);
        if (e10 >= 0) _bigPow10(&bigN,e10); else _bigPow10(&bigD,-e10);
        rv.u = _round(0);
    }
ret:
    if (se) *se = (char *)s;
    if (sign) rv.u ^= 0x8000000000000000ull;
    return rv.d;
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//      23-12-26    First version.
//
// ***************************************************************************************
