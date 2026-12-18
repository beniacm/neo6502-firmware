// Options and the layout of struct hda (hda.h), for C and assembler. hda.c checks the offsets.
#ifndef HDA_OFFSETS_H
#define HDA_OFFSETS_H

#ifndef HDA_ECC256
#define HDA_ECC256 1                    // 1: ECC by a 256 byte table, 0: by a 16 byte table (slower)
#endif
#ifndef HDA_STEREO
#define HDA_STEREO 0                    // 0: the queue holds one 16 bit value, 1: left | right << 16
#endif
#ifndef HDA_VALID
#define HDA_VALID 0                     // IEC 60958 validity bit of every sample (0: valid)
#endif
#define HDA_QUEUE 16                    // samples in the queue between the cores (a power of two)
#define HDA_PRIME 4                     // after it ran empty the reader waits for this many

#if HDA_ECC256                          // (no ?: here: the assembler reads this too)
#define HDA_ECC_SIZE    256
#else
#define HDA_ECC_SIZE    16
#endif
#if HDA_STEREO
#define HDA_SAMPLE_SIZE 4
#else
#define HDA_SAMPLE_SIZE 2
#endif

#define HDA_O_CYCLE   0
#define HDA_O_FRAME   1
#define HDA_O_INFO    2
#define HDA_O_PRIME   3
#define HDA_O_RD      4
#define HDA_O_WR      5
#define HDA_O_UNDER   6
#define HDA_O_LAST    8
#define HDA_O_OVER    12
#define HDA_O_QUEUE   16
#define HDA_O_CSTAB   (HDA_O_QUEUE + HDA_QUEUE * HDA_SAMPLE_SIZE)
#define HDA_O_HDR     (HDA_O_CSTAB + 40)
#define HDA_O_FIXED   (HDA_O_HDR + 20)
#define HDA_O_T0      (HDA_O_FIXED + 36)
#define HDA_O_T12     (HDA_O_T0 + 72)
#define HDA_O_TACR    (HDA_O_T12 + 64)
#define HDA_O_ECC     (HDA_O_TACR + 24)
#define HDA_O_ISL0    (HDA_O_ECC + HDA_ECC_SIZE)
#define HDA_O_ISL12   (HDA_O_ISL0 + 72)
#define HDA_SIZE      (HDA_O_ISL12 + 208)
#endif
