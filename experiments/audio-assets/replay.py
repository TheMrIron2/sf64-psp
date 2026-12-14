"""Run captured input lists twice with the actual scalar mixer on a little endian host."""
import ctypes as ct
from collections import Counter, defaultdict
import io
import struct
import sys
from banks import samples, OUT
from rank import capture, root
from decoder import compile_code, mixer, prefix

code = prefix + '''
static unsigned char ram[64<<20];
#define PTR(n) (ram+((n)&0x3ffffff))
''' + mixer[mixer.index('static void* psp_audio_memset'):]
code = code.replace('*) w1)', '*) PTR(w1))').replace('*) w1,', '*) PTR(w1),')
code += '''
void reset(void) {
    memset(&rspa, 0, sizeof(rspa));
    rspa.guard_before = rspa.guard_after = DMEM_GUARD_VALUE;
}
void input(u32 addr, void* src, unsigned bytes) { memcpy(PTR(addr),src,bytes); }
int step(unsigned a, unsigned b) {
    Acmd cmd = {{a,b}};
    return PspAudioMixer_ExecuteCommandList(&cmd,1) || !PspAudioMixer_ValidateState();
}
void output(void* dst, unsigned op, unsigned addr, unsigned size) {
    if (op == 21) memcpy(dst,PTR(addr),size);
    else {
        memcpy(dst,BUF_U8(rspa.out),size);
        if (op == 5) memcpy((u8*)dst+size,PTR(addr),32);
    }
}
'''
lib = compile_code('replay.so',code)
linear = (OUT/'all.pcm').read_bytes()
offsets = {k:p for k,p,v,n in (map(int,x.split()) for x in (OUT/'offsets.txt').read_text().splitlines())}


def run(commands, inputs, decodes, direct):
    lib.reset()
    for addr,data in inputs:
        lib.input(addr,data,len(data))
    skip = set()
    for i,(a,b) in enumerate(commands):
        if a>>24 == 1:
            assert commands[i-1][0]>>24 == 8
            j = i-2
            if commands[j][0]>>24==15:
                j -= 1
            if commands[i-1][1]&65535:
                assert commands[j][0]>>24==20
                skip.add(j)
    d = 0
    size = 0
    for i,(a,b) in enumerate(commands):
        op = a>>24
        if direct and (i in skip or op in (11,15)):
            continue
        if op == 8:
            size = b&65535
        if op == 1:
            _,_,k,pos,flags,_ = decodes[d]
            d += 1
            assert flags>>16 == (a>>16)&255 and size==2*(flags&65535)
            size = 32+((size+31)&~31)
            if direct:
                frame = (pos>>4) + int(bool((pos&15) or flags>>16==2))
                start = offsets[k]+frame*32
                assert (frame*32+size)<=((samples[k]['end']+15)//16+1)*32
                lib.input(0,linear[start:start+size],size)
                a,b = (20<<24) | (size//16<<16) | (commands[i-1][1]>>16),0
        assert lib.step(a,b)==0
        if op in (1,5,21):
            if op==21:
                size = (a>>16&255)*16
            buf = ct.create_string_buffer(size+32*(op==5))
            lib.output(buf,op,b,size)
            yield (i,op,buf.raw)
    assert d==len(decodes)


for scene in sys.argv[1:] or 'AB':
    by_job = defaultdict(list)
    for row in capture(scene):
        by_job[row[0]].append(row)
    stream = io.BytesIO((root/scene/'commands.bin').read_bytes())
    totals = Counter()
    while head := stream.read(8):
        job,n = struct.unpack('<II',head)
        commands = list(struct.iter_unpack('<II',stream.read(n*8)))
        inputs = [(b,stream.read(struct.unpack('<I',stream.read(4))[0])) for a,b in commands]
        reference = list(run(commands,inputs,by_job[job],False))
        trial = list(run(commands,inputs,by_job[job],True))
        assert len(reference)==len(trial)
        for (i,op,ref),(j,other,out) in zip(reference,trial):
            assert (i,op)==(j,other) and ref==out, (scene,job,i,op,ref[:16].hex(),out[:16].hex())
            totals[op] += 1
        totals['jobs'] += 1
    print(scene,totals)
