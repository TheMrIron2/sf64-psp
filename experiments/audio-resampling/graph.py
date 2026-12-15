"""Generate self-contained graph operands and signed Q15 checks for upstream vmee."""
from pathlib import Path
import random
import re
import subprocess
import sys

out = Path('build/experiments/audio-resampling')
kit = out/'toolkit'
assert subprocess.check_output(['git','-C',kit,'rev-parse','HEAD'],text=True).strip() == 'f9178abcf9096923ba0361f5f86a5a082928b438'
for name, revision in {
        'me-core-mapper': '0197c99ea581d728188af30ccfd9bb5f7afe6280',
        'me-injected-syscall': '68c95326eb54ea448cfa6e77c209d38584181465',
        'me-vme-samples': '6054db2ce60384f436213cedda4b1456bf8f2595'}.items():
    assert subprocess.check_output(['git','-C',kit/name,'rev-parse','HEAD'],text=True).strip() == revision
src = Path('src/psp/audio_mixer.c').read_text().split('resample_table[64][4] = {')[1].split('};')[0]
table = [int(x,16) for x in re.findall('0x[0-9a-f]+', src)]
table = [x-65536 if x>=32768 else x for x in table]
assert len(table)==256


def generate(name, n, pitch, phase, fixed):
    rng = random.Random(64)
    x = [rng.randrange(-32768,32768) for _ in range(2*n+4)]
    x[:16] = [16384,-16384,16383,-16385,32767,32767,32767,-32768,-32768,-32768,-32768,32767,0,1,-1,0]
    pos = [phase + j*pitch*2 for j in range(n)]
    arrays = {}
    terms = []
    expected = [0]*n
    for i in range(4):
        samples = [x[(p>>16)+i] for p in pos]
        coeff = [table[((p>>10)&63)*4+i] for p in pos]
        arrays['top'+str(i)] = samples
        if not fixed:
            arrays['base'+str(i)] = coeff
        else:
            assert min(coeff)==max(coeff)
        factor = str(coeff[0]) if fixed else f'base{i}'
        terms.append(f'(round(top{i} * {factor}) >> 15)')
        for k,(a,b) in enumerate(zip(samples,coeff)):
            expected[k] += (a*b + 16384) >> 15
    decl = []
    loads = []
    for key, values in arrays.items():
        decl.append(f'volatile Buffer x{key}[{n}] = {{'+','.join(map(str,values))+'};')
        loads.append(f'''  Transfer t{key} = {{ memory: x{key}, count: {n-1} }};
  .load {{ .transfer = t{key}; .scope = global; .offsets {{ .{key} = 0; }} }}''')
    a,b,c,d = terms
    source = '\n'.join(decl) + f'''
volatile Buffer output[{n}] = {{ 0 }};
@emulate "{name}"
.kernel fir pipeline {{
{chr(10).join(loads)}
  Transfer dst = {{ memory: output, count: {n-1} }};
  .flow {{
    .count = {n-1};
    Slot left = {a} + {b};
    Slot right = {c} + {d};
    .slot = sat(left + right, 16);
  }}
  .store {{ .transfer = dst; .scope = global; }}
}}
@kernel fir config | exec | clear
void run(void) {{
}}
'''
    path = out/(name+'.vmeg.cpp')
    path.write_text(source)
    dest = out/(name+'.cpp')
    subprocess.run(['python3',kit/'vmegc.py',path,'-o',dest],check=True)
    if '--run' in sys.argv:
        trace = out/(name+'.trace')
        output = subprocess.check_output(['python3',kit/'vmeemu.py','--run',name,path,'--trace',trace,
                                          '--buffers-start',str(0 if fixed else 1024),
                                          '--buffers-words',str(n)],text=True)
        (out/(name+'.dump')).write_text(output)
        words = output.split('Buffer: BASE 1')[1].split('Buffer:')[0]
        actual = [int(x,16) for x in re.findall(r'0x[0-9a-f]+',words)]
        assert actual == [max(-32768,min(32767,y)) & 0xffffffff for y in expected], name
        image = [0]*106
        triggers = 0
        for line in trace.read_text().rsplit('W 0x440ff008 0x40',1)[1].splitlines():
            if line.startswith('W '):
                addr,val = [int(x,16) for x in line.split()[1:]]
                if 0x440f8000 <= addr < 0x440f8000+106*4:
                    image[(addr-0x440f8000)//4] = val
                if addr==0x440ff008 and val==0x18:
                    triggers += 1
        assert triggers==1 and image[64]==0x10000+n-1
        print(name,n,'matched',sum(bool(x) for x in image),'nonzero registers')
        return image


images = [generate('generic',176,0x9567,0x4def,False), generate('constant',176,0x8000,0,True)]
if '--run' in sys.argv:
    (out/'images.h').write_text('static const unsigned graph[2][106] = {\n'+
                                ',\n'.join('{'+','.join(map(hex,img))+'}' for img in images)+'};\n')

# Replay the grouped halfword transport with the generated context
if '--run' in sys.argv:
    sys.path.insert(0,str(kit))
    from vmee.machine import Emulator
    from vmee.dmac import DMAC_BASE
    import struct

    def grouped(n, pitch, phase):
        em = Emulator()
        unit = pitch == 32768
        ctx = images[int(unit)].copy()
        offset = 512 if unit else 1024
        for lane in range(4):
            for reg in ([33] if unit else [33,39]):
                ctx[reg+18*lane] += 128
                ctx[reg+18*lane+1] = 65536+n-1
            if unit:
                ctx[9+2*lane] = table[(phase>>10)*4+lane] & 0xffffffff
        ctx[63] = 0x840c0000 | offset
        ctx[64] = 65536+n-1
        em.registers[:] = ctx

        def dma(words, dst, dims, size, steps, ctrl=0x52):
            packed = struct.pack(f'<{len(words)}h',*words)
            em.put_memory(0x10000,[v for v, in struct.iter_unpack('<I',packed)])
            for i,v in [(4,0x40010000),(5,dims),(6,dst),(8,2),(9,size),(10,steps),(2,ctrl)]:
                em.write(DMAC_BASE+i*4,v)
        x = [((j*31067+phase)%65536)-32768 for j in range(2*n+8)]
        expected, samples, coefficients = [], [], []
        for j in range(n):
            pos = phase + 2*pitch*j
            index = pos>>16
            row = (pos>>10)&63
            a = x[index:index+4]
            b = table[row*4:row*4+4]
            samples.extend(a)
            coefficients.extend(b)
            expected.append(max(-32768,min(32767,sum((c*d+16384)>>15 for c,d in zip(a,b)))))
        if unit:
            dma(x,0x8080,3<<16|n-1,n-1,2048<<16|1)
        else:
            dma(samples,0x8080,4*n-1,3,65536+2048)
            dma(coefficients,128,4*n-1,3,65536+2048)
        em.write(DMAC_BASE+8,0x18)
        dma([0]*n,2048+offset,n-1,0,0,0x5a)
        actual = struct.unpack(f'<{n}h',struct.pack(f'<{n//2}I',*em.get_memory(0x10000,n//2)))
        assert list(actual)==expected,(n,pitch,phase)
    for n in (8,64,160,176,184,192):
        for pitch in (1,0x4000,0x5800,0x8000,0x9567,0xffff):
            for phase in (0,0x4def,0xffff):
                grouped(n,pitch,phase)
    print('108 grouped transport comparisons passed')
