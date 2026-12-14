"""Measure the lossy path and export local waveform and spectral comparisons."""
import array
import cmath
import csv
import ctypes as ct
import math
import random
import wave
from collections import defaultdict
from banks import samples, OUT
from decoder import compile_code, here

pcm = (OUT/'all.pcm').read_bytes()
vag = (OUT/'all.vag').read_bytes()
codec = compile_code('quality.so',(here/'encode.c').read_text())
examples = {0x67d370: ('strings',22627), 0x687770: ('sustain',12700),
            0x29390: ('effect',32000), 0x698330: ('drum',32000), 0x3adc30: ('radio',7000)}
folder = OUT/'listening'
folder.mkdir(exist_ok=True)
stats = defaultdict(lambda: [0,0,0,0])
rng = random.Random(64)


def db(signal,error):
    return 10*math.log10(signal/error) if error and signal else None


def export(k,a,b,s):
    name,rate = examples[k]
    with (folder/(name+'.csv')).open('w') as stream:
        w = csv.writer(stream)
        w.writerow(['index','PCM','VAG'])
        w.writerows((i,x,y) for i,(x,y) in enumerate(zip(a,b)))
    with (folder/(name+'-spectrum.csv')).open('w') as stream:
        w = csv.writer(stream)
        w.writerow(['Hz','PCM_dBFS','VAG_dBFS','residual_dBFS'])
        start = s['start'] if s['count'] else len(a)//4
        for j in range(257):
            basis = [(1-math.cos(2*math.pi*i/512))*cmath.exp(-2j*math.pi*i*j/512) for i in range(512)]
            x,y = (sum(r*t for r,t in zip(basis,z[start:start+512])) for z in (a,b))
            w.writerow([j*rate/512]+[20*math.log10(max(abs(z)/8388608,1e-10)) for z in (x,y,x-y)])
    for tag,z in [('pcm',a),('vag',b)]:
        with wave.open(str(folder/(name+'-'+tag+'.wav')),'wb') as wav:
            wav.setparams((1,2,rate,0,'NONE','NONE'))
            wav.writeframes((z+z[s['start']:]*2 if s['count'] else z).tobytes())


with (OUT/'quality.csv').open('w') as fp:
    w = csv.writer(fp)
    w.writerow(['offset','bank','n','rms','peak','snr_db','pcm_loop_jump','vag_loop_jump','jump_error'])
    jumps = []
    for line in (OUT/'offsets.txt').read_text().splitlines():
        k,p,v,n = map(int,line.split())
        s = samples[k]
        length = s['end']
        a = array.array('h',pcm[p+32:p+32+length*2])
        blocks = vag[v:v+20*((n+27)//28)]
        decoded = ct.create_string_buffer(2*n)
        codec.seek(blocks,0,decoded,n)
        for pos in [0,1,15,16,27,28,n-1,s['start']+16]+[rng.randrange(n) for _ in range(12)]:
            count = min(n-pos, rng.randrange(1,386))
            dest = ct.create_string_buffer(count*2)
            codec.seek(blocks,pos,dest,count)
            assert dest.raw == decoded.raw[2*pos:2*(pos+count)]
        b = array.array('h',decoded.raw[32:32+length*2])
        signal = sum(x*x for x in a)
        error = sum((x-y)**2 for x,y in zip(a,b))
        peak = max(abs(x-y) for x,y in zip(a,b))
        for group in (s['bank'],'all'):
            row = stats[group]
            row[0] += length
            row[1] += signal
            row[2] += error
            row[3] = max(row[3],peak)
        jump = []
        if s['count']:
            x,y = a[s['start']]-a[-1],b[s['start']]-b[-1]
            jumps.append(abs(x-y))
            jump = [x,y,abs(x-y)]
        w.writerow([hex(k),s['bank'],length,math.sqrt(error/length),peak,db(signal,error),*jump])
        if k in examples:
            export(k,a,b,s)
for group,(n,signal,error,peak) in stats.items():
    print(group,n,'rms',round(math.sqrt(error/n),2),'peak',peak,'SNR',round(db(signal,error),2))
print('loop delta',len(jumps),'mean',sum(jumps)/len(jumps),'max',max(jumps))
