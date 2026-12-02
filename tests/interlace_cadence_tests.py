"""Compare completed frames against independent FFmpeg 6.1 interlace/telecine runs."""
from pathlib import Path
from fractions import Fraction
import json, subprocess, sys

checker=Path(sys.argv[1]).resolve();d=Path(sys.argv[2]).resolve();d.mkdir(parents=True,exist_ok=True)
reports=[]
def ffmpeg(*args):
    return subprocess.check_output(['ffmpeg','-hide_banner','-loglevel','error','-y',*map(str,args)])
def source(name,rate,count,kind='phase',interlaced=False,audio=False,w=32,h=32,vfr=False,container='mkv'):
    path=d/(name+'.'+container);rate=Fraction(rate)
    lum={'phase':'16+mod(N,200)','stripes':'if(mod(Y,2),235,16)','white':'235'}[kind]
    graph=f"nullsrc=s={w}x{h}:r={rate},format=yuv422p,geq=lum='{lum}':cb=128:cr=128"
    if interlaced:graph+=',setfield=tff'
    if vfr:graph+=",select='if(lt(n,24),1,not(mod(n,2)))'"
    args=['-f','lavfi','-i',graph]
    if audio:args+=['-f','lavfi','-i',f'sine=frequency=1000:sample_rate=48000:duration={float(Fraction(count,rate))}']
    args+=['-frames:v',str(count),'-c:v','ffv1','-color_range','tv','-colorspace','smpte170m']
    if interlaced:args+=['-field_order','tt']
    if vfr:args+=['-fps_mode','vfr']
    if audio:args+=['-c:a','pcm_s16le']
    ffmpeg(*args,path);return path
def run(name,path,rate,scan='tff',choice=0,controls=None,w=32,h=32,seek=0):
    out=d/name;cfg=out.with_suffix('.json');rate=Fraction(rate)
    cfg.write_text(json.dumps({'controls':{str(k):v for k,v in {1232:6,1238:choice,**(controls or {})}.items()},'test_dump_all_frames':True,'seek':seek}))
    p=subprocess.run([str(checker),str(path),str(out),str(w),str(h),str(rate.denominator),str(rate.numerator),scan,'1','1','0','@'+str(cfg)],capture_output=True,text=True,timeout=35)
    if p.returncode:raise RuntimeError(name+': '+p.stderr)
    result=json.loads(p.stdout);pixels=out.with_suffix('.uyvy').read_bytes()
    assert len(pixels)==result['frames']*w*h*2,name
    assert result['audio_sample_frames']==result['frames']*rate.denominator*48000//rate.numerator,name
    reports.append({'name':name,**result});return pixels,result
def reference(path,chain):
    return ffmpeg('-i',path,'-an','-vf',chain,'-pix_fmt','uyvy422','-f','rawvideo','-')

stripes=source('stripes',50,20,'stripes')
native=[]
for choice,lowpass in enumerate(('off','linear','complex')):
    for scan in ('tff','bff'):
        pix,result=run(f'native_{choice}_{scan}',stripes,25,scan,choice)
        expected=reference(stripes,f'fps=50:start_time=0:round=near,format=yuv422p,interlace=scan={scan}:lowpass={lowpass},format=uyvy422')
        assert pix==expected,'Native FFmpeg mode mismatch: '+lowpass+'/'+scan
        assert f'lowpass={lowpass}' in result['filter'] and not result['telecine']
        if scan=='tff':native.append(pix)
assert native[0]!=native[1],'Simple still smooths the source'
assert [native[0][y*64+1] for y in range(32)]==[16 if y%2==0 else 235 for y in range(32)]
pix,result=run('alternate_cpp',stripes,25,choice=3)
assert 'interlace=' not in result['filter'] and not result['telecine']
levels=[pix[y*64+1] for y in range(32)]
assert levels[0]==71 and levels[-1]==180 and all(v==126 for v in levels[1:-1]),levels
motion=source('alternate_motion',50,20)
for scan in ('tff','bff'):
    pix,result=run('alternate_temporal_'+scan,motion,25,scan,choice=3)
    assert pix==reference(motion,f'fps=50:start_time=0:round=near,format=yuv422p,interlace=scan={scan}:lowpass=off,format=uyvy422'),'Alternate field order changed'

cases=[('film_ntsc',Fraction(24000,1001),24,Fraction(30000,1001),'23'),
       ('film_60',Fraction(24),24,Fraction(30),'23'),
       ('film_pal',Fraction(24),24,Fraction(25),'222222222223'),
       ('pal_60',Fraction(25),25,Fraction(30),'23232')]
film=None
for name,rate,count,out,pattern in cases:
    path=source(name,rate,count,audio=True)
    if name=='film_ntsc':film=path
    for scan in ('tff','bff'):
        pix,result=run(name+'_'+scan,path,out,scan)
        expected=reference(path,f'format=yuv422p,telecine=first_field={"top" if scan=="tff" else "bottom"}:pattern={pattern},format=uyvy422')
        assert pix==expected,'Telecine differs from stock FFmpeg: '+name+'/'+scan
        assert result['telecine']==pattern and 'interlace=' not in result['filter']
        assert result['frames']==(25 if name=='film_pal' else 30),result
        assert result['nonzero_samples']>0,'Audio timeline was lost'
        assert abs(float(Fraction(result['frames'],out)-Fraction(count,rate)))<Fraction(1,100000)
    for choice in (1,2,3,4):
        pix,result=run(name+'_ignored_'+str(choice),path,out,choice=choice)
        assert pix==reference(path,f'format=yuv422p,telecine=pattern={pattern},format=uyvy422'),'Telecine applies disabled smoothing'
        assert result['telecine']==pattern

pal=d/'pal_60.mkv'
pix,result=run('telecine_seek',pal,30,seek=.2)
assert result['telecine']=='23232' and result['frames']==24
assert pix==reference(pal,'trim=start=0.2,setpts=PTS-0.2/TB,format=yuv422p,telecine=pattern=23232,format=uyvy422')
pix,result=run('telecine_trim',pal,30,controls={1254:True,1256:'0.2',1258:'0.8',1259:1})
assert result['telecine']=='23232' and result['frames']==18
assert pix==reference(pal,'trim=start=0.2:end=0.8,setpts=PTS-0.2/TB,format=yuv422p,telecine=pattern=23232,format=uyvy422')

for name,rate,out in [('24_to_fractional',24,Fraction(30000,1001)),('fractional_to_60',Fraction(24000,1001),30),('fractional_to_pal',Fraction(24000,1001),25),('high_rate',120,25),('low_rate',17,Fraction(30000,1001))]:
    path=source(name,rate,int(rate)+1)
    pix,result=run(name,path,out)
    expected=reference(path,f'fps={out*2}:start_time=0:round=near,format=yuv422p,interlace=scan=tff:lowpass=off,format=uyvy422')
    assert pix==expected and not result['telecine'],'Other rate bypasses ordinary path: '+name

vfr=source('vfr_24',24,60,vfr=True)
pix,result=run('vfr_ordinary',vfr,30)
assert not result['telecine'],'Variable frame rate selected telecine'
assert pix==reference(vfr,'fps=60:start_time=0:round=near,format=yuv422p,interlace=scan=tff:lowpass=off,format=uyvy422')

interlaced=source('interlaced25',25,25,interlaced=True)
pix,result=run('bob_50_not_film25',interlaced,30)
assert not result['telecine'],'25i confused with progressive 25 fps'
assert pix==reference(interlaced,'bwdif=mode=send_field:parity=auto:deint=interlaced,fps=60:start_time=0:round=near,format=yuv422p,interlace=scan=tff:lowpass=off,format=uyvy422')
bob=source('interlaced12_5',Fraction(25,2),25,interlaced=True)
pix,result=run('bob_25_selects_telecine',bob,30)
assert result['telecine']=='23232' and result['frames']==60,'Effective post-bob rate not used'
assert pix==reference(bob,'bwdif=mode=send_field:parity=auto:deint=interlaced,format=yuv422p,telecine=pattern=23232,format=uyvy422')

for choice in range(5):
    pix,result=run('progressive_ignores_'+str(choice),stripes,25,scan='p',choice=choice)
    assert not result['telecine'] and 'interlace=' not in result['filter']
    assert pix==reference(stripes,'fps=25:start_time=0:round=near,format=uyvy422'),'Progressive output is smoothed'

# Use a time base that represents 1001/60000 exactly. Millisecond container
# timestamps can legitimately produce extra fps drop/repeat events near the
# rounding boundary; the ordinary path intentionally follows those timestamps.
near=source('fractional60',Fraction(60000,1001),2400,container='nut')
pix,result=run('near60_to_60i',near,30)
assert not result['telecine']
phases=[]
for pos in range(0,len(pix),32*32*2):phases.extend((pix[pos+1],pix[pos+65]))
repeats=[i for i in range(1,len(phases)) if phases[i]==phases[i-1]]
assert len(repeats)>=2 and all(b-a==1001 for a,b in zip(repeats,repeats[1:])),repeats

white=source('white480',50,10,'white',w=720,h=480)
for choice in range(5):
    pix,result=run('ntsc_top6_'+str(choice),white,25,choice=choice,w=720,h=486)
    expected=bytes((128,16,128,16))*(720*6//2)+bytes((128,235,128,235))*(720*480//2)
    assert pix==expected*result['frames'],'Interlace changed the six black rows above the picture'

(d/'results.json').write_text(json.dumps(reports,indent=2)+'\n')
print('PASS:',len(reports),'interlace/cadence integration cases; stock FFmpeg reference frames, audio and exact rates')
