// Bench harness for the firmware's sound engine (common/sources/interface/sndcreator.cpp and
// sndmanager.cpp), built for the PC. Reads a script on stdin, writes signed 16 bit stereo to
// the file named on the command line (then the sample rate, 32000 if not given). test.py drives it.
#include "common.h"

uint8_t cpuMemory[0x10000], gfxObjectMemory[0x8000], graphicsMemory[320*240];
static int rate = 32000;

int SNDGetSampleFrequency(void) { return rate; }
uint32_t SNDLock(void) { return 0; }
void SNDUnlock(uint32_t) {}
int RSDGetSample(void) { return 0; }
const uint8_t *FLSStore(void) { return NULL; }

int main(int argc,char **argv) {
    FILE *out = fopen(argc > 1 ? argv[1] : "out.raw","wb");
    char cmd[32];
    long tick = 0, n = 0;
    if (argc > 2) rate = atoi(argv[2]);
    SNDManager();                                   // (the firmware does this as it starts)
    while (scanf("%31s",cmd) == 1) {
        if (!strcmp(cmd,"poke") || !strcmp(cmd,"gpoke")) {
            unsigned a,count,b; scanf("%x %u",&a,&count);
            for (unsigned i = 0;i < count;i++) { scanf("%x",&b); (cmd[0] == 'g' ? gfxObjectMemory : cpuMemory)[a+i] = b; }
        }
        else if (!strcmp(cmd,"play")) {
            unsigned v,pitch,vol,addr,bank; int pan; uint8_t p[8];
            scanf("%u %u %u %d %x %x",&v,&pitch,&vol,&pan,&addr,&bank);
            p[0] = v;p[1] = pitch & 255;p[2] = pitch >> 8;p[3] = vol;p[4] = pan;p[5] = addr & 255;p[6] = addr >> 8;p[7] = bank;
            int e = SNDVoicePlay(p);
            printf("play %d %d\n",e,p[0]);
        }
        else if (!strcmp(cmd,"release")) { unsigned v; scanf("%u",&v); SNDVoiceRelease(v); }
        else if (!strcmp(cmd,"set")) { unsigned v,w,x; scanf("%u %u %u",&v,&w,&x); SNDVoiceSet(v,w,x); }
        else if (!strcmp(cmd,"legacy")) {
            int ch; SOUND_UPDATE u; scanf("%d %d %d %d %d %d",&ch,&u.frequency,&u.timeCS,&u.slide,&u.type,&u.volume);
            SNDPlay(ch,&u);
        }
        else if (!strcmp(cmd,"sfx")) { int ch,e; scanf("%d %d",&ch,&e); SFXPlay(ch,e); }
        else if (!strcmp(cmd,"reset")) { SNDResetAll(); }
        else if (!strcmp(cmd,"song")) {
            unsigned c,addr,bank; uint8_t p[8]; scanf("%u %x %x",&c,&addr,&bank);
            p[0] = c;p[1] = addr & 255;p[2] = addr >> 8;p[3] = bank;
            int e = SNDSong(p);
            printf("song %d %d %d %d\n",e,p[0],p[1] | (p[2] << 8),p[3]);
        }
        else if (!strcmp(cmd,"settings")) {
            unsigned m; uint8_t p[8]; scanf("%u",&m); p[0] = m; SNDSettings(p);
            printf("settings %d %d\n",p[0],p[1]);
        }
        else if (!strcmp(cmd,"run")) {
            long count; scanf("%ld",&count);
            for (long i = 0;i < count;i++,n++) {
                if (n * 50 / rate != tick) { tick = n * 50 / rate; SNDManager(); }
                uint32_t s = SNDGetNextSampleStereo();
                int16_t lr[2] = { (int16_t)(s & 0xFFFF),(int16_t)(s >> 16) };
                fwrite(lr,2,2,out);
            }
        }
    }
    fclose(out);
    return 0;
}
