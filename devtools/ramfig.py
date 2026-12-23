#!/usr/bin/env python3
# ramfig.py ELF: the RAM and flash figures of a firmware build (arm-none-eabi-nm and -size on
# the PATH). heap_left is what the linker leaves for the heap; the firmware wants 12,032 bytes
# of it (the display's start and the USB stacks), so heap_left - 12032 is the margin.
import subprocess,sys
e=sys.argv[1]
nm=subprocess.run(['arm-none-eabi-nm','-S',e],capture_output=True,text=True).stdout
d={}
for l in nm.split('\n'):
    p=l.split()
    if len(p)>=3: d[p[-1]]=p
end=int(d['__bss_end__'][0],16); lim=int(d['__HeapLimit'][0],16)
g=int(d['graphicsMemory'][1],16)
sec=subprocess.run(['arm-none-eabi-size','-A',e],capture_output=True,text=True).stdout
s={}
for l in sec.split('\n'):
    p=l.split()
    if len(p)==3 and p[1].isdigit(): s[p[0]]=int(p[1])
flash=sum(s.get(k,0) for k in ('.boot2','.text','.rodata','.ARM.extab','.ARM.exidx','.binary_info','.data'))
print(f"LINKED store={g} data={s.get('.data')} bss={s.get('.bss')} bss_end={end-0x20000000} heap_left={lim-end} heap_left_at_128k={lim-end-(131072-g)} text={s.get('.text')} rodata={s.get('.rodata')} flash_image={flash}")
