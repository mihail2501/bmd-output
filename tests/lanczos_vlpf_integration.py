"""Test field geometry, temporal independence and real Lanczos3 antialiasing.

Independent floating-point sinc reference, not production Q18 coefficients.
Usage: lanczos_vlpf_integration.py media-check diagnostic-check scratch
"""
from pathlib import Path
from fractions import Fraction
import json,subprocess,sys,time
import numpy as np

P=Path(sys.argv[1]).resolve();DG=Path(sys.argv[2]).resolve();D=Path(sys.argv[3]).resolve();D.mkdir(parents=True,exist_ok=True);results=[]
def run(args):
 p=subprocess.run(list(map(str,args)),capture_output=True,timeout=90)
 assert p.returncode==0,(str(args[0]),p.stderr.decode(errors='replace'));return p.stdout
def ff(*args):return run(['ffmpeg','-v','error','-nostdin','-filter_threads','2','-filter_complex_threads','2','-y',*args])
def fixture(name,h=32,w=64,rate=Fraction(50),count=12,kind='pattern'):
 rate=Fraction(rate);raw=D/(name+'.yuv');file=D/(name+'.nut');data=[]
 y,x=np.mgrid[:h,:w];cy,cx=np.mgrid[:h,:w//2]
 for n in range(count):
  if kind=='pattern':Y=48+(x*7+y*13+n*11)%160;U=48+(cx*3+cy*29+n*7)%160;V=48+(cx*5+cy*17+n*19)%160
  elif kind=='constant':Y=np.full((h,w),48+n*3);U=np.full((h,w//2),80+n*2);V=np.full((h,w//2),160-n*3)
  elif kind=='ramp':Y=48+y+(n%2)*20+np.zeros_like(x);U=70+cy;V=100+cy
  else:
   f=float(kind);Y=np.broadcast_to(np.rint(128+64*np.cos(2*np.pi*f*y)),(h,w));U=np.full((h,w//2),128);V=U
  data.extend(a.astype('uint8').tobytes() for a in (Y,U,V))
 raw.write_bytes(b''.join(data))
 ff('-f','rawvideo','-pixel_format','yuv422p','-video_size',f'{w}x{h}','-framerate',rate,'-i',raw,
    '-f','lavfi','-i',f'sine=frequency=997:sample_rate=48000:duration={float(count/rate)}',
    '-c:v','ffv1','-color_range','tv','-colorspace','smpte170m','-c:a','pcm_s16le',file)
 return file
def render(tag,file,w,h,rate=Fraction(25),scan='tff',choice=4,extra=None,seek=0):
 rate=Fraction(rate);cfg=D/(tag+'.json');out=D/tag
 item={'controls':{str(k):v for k,v in {1232:6,1234:1,1236:11,1238:choice,**(extra or {})}.items()},'test_dump_all_frames':True,'seek':seek}
 cfg.write_text(json.dumps(item));start=time.perf_counter()
 m=json.loads(run([P,file,out,w,h,rate.denominator,rate.numerator,scan,1,1,0,'@'+str(cfg)]))
 a=np.frombuffer(Path(str(out)+'.uyvy').read_bytes(),np.uint8).reshape(-1,h,w*2).copy();pcm=Path(str(out)+'.s16').read_bytes()
 assert len(a)==m['frames']>0 and m['audio_sample_frames']==m['frames']*48000*rate.denominator//rate.numerator,m
 return a,pcm,m,item,time.perf_counter()-start

# Pixel centres coincide with the retained full-frame row, with a 2-row step
# in either field. np.sinc already includes pi. Replicate boundaries explicitly.
offsets=np.arange(-5,6);weights=np.sinc(offsets/2)*np.sinc(offsets/6);weights/=weights.sum()
def reference(a,scan):
 n,h,stride=a.shape;out=np.empty((n//2,h,stride),np.float64)
 for parity in (0,1):
  t=parity if scan=='tff' else 1-parity;rows=np.arange(parity,h,2);summed=np.zeros((n//2,len(rows),stride))
  for d,k in zip(offsets,weights):summed+=a[t:2*(n//2):2,np.clip(rows+d,0,h-1),:].astype(float)*k
  out[:,parity::2]=summed
 return np.floor(np.clip(out,0,255)+.5).astype('uint8')
def compare(name,file,w,h,rate=Fraction(25),extra=None,top=0,seek=0,exact=False):
 pre,prepcm,_,_,_=render(name+'-progressive',file,w,h,rate*2,'p',extra=extra,seek=seek)
 for scan in ('tff','bff'):
  a,pcm,m,item,seconds=render(name+'-'+scan,file,w,h,rate,scan,extra=extra,seek=seek)
  work=pre[:,top:];expected=reference(work,scan)
  if top:expected=np.concatenate((pre[:len(expected),:top],expected),axis=1)
  assert a.shape==expected.shape,(name,scan,a.shape,expected.shape)
  error=np.abs(a.astype(int)-expected.astype(int));assert error.max()<=int(not exact),(name,scan,int(error.max()))
  simple,plainpcm,plain,_,_=render(name+'-simple-'+scan,file,w,h,rate,scan,0,extra=extra,seek=seek)
  assert m['frames']==plain['frames'] and pcm==plainpcm,(name,'cadence/PCM changed')
  assert not m['telecine'] and 'interlace=' not in m['filter'],m
  results.append({'name':name+'-'+scan,'frames':len(a),'max_reference_error':int(error.max()),'PCM_unchanged':True,'elapsed_seconds':seconds})
 return pre

for h in (2,6,32,480,486,576,1080):compare('height-'+str(h),fixture('height-'+str(h),h),64,h)
compare('constant-levels',fixture('constant-levels',kind='constant'),64,32,exact=True)
ramp=fixture('phase-ramp',h=96,kind='ramp');pre=compare('phase-ramp',ramp,64,96,exact=True)
for scan in ('tff','bff'):
 a,_,_,_,_=render('ramp-centres-'+scan,ramp,64,96,scan=scan)
 for parity in (0,1):
  t=parity if scan=='tff' else 1-parity
  assert np.array_equal(a[:,6+parity:90:2,1::2],pre[t::2,6+parity:90:2,1::2]),'Field centres shifted'
 results.append({'name':'field-centres-'+scan,'ramp_centres_exact':True})
compare('ntsc-5994',fixture('ntsc-5994',h=480,rate=Fraction(60000,1001)),64,480,Fraction(30000,1001))

# Distinguish antialiasing from indiscriminate blur: preserve a resolvable
# 8-row sinusoid better than Linear, suppress a supra-field-Nyquist sinusoid.
for f in ('0.125','0.375'):
 file=fixture('frequency-'+f,h=192,kind=f)
 a,_,_,_,_=render('frequency-'+f+'-lanczos',file,64,192)
 linear,_,_,_,_=render('frequency-'+f+'-linear',file,64,192,choice=1)
 def amplitude(v):return float(np.std(v[0,12:180:2,1].astype(float)))
 ratio=amplitude(a)/amplitude(linear)
 assert ratio>1.1 if f=='0.125' else ratio<.2,(f,ratio)
 results.append({'name':'frequency-'+f,'RMS_vs_linear':ratio})

# Stable Trim/seek field pairing and independent source audio remain intact.
long=fixture('long',h=48,count=40)
compare('trim-aligned',long,64,48,extra={1254:True,1259:1,1256:'.13',1258:'.54'})
compare('seek-aligned',long,64,48,extra={1254:True,1259:1,1256:'.04',1258:'.54'},seek=.13)
compare('crop-and-upscale',long,96,64,extra={1241:True,1243:'2',1246:'2',1249:'2',1252:'2',1232:0})

# The six agreed black rows are inserted after reduction. A true 486-line
# source uses all 486 rows, including both field boundaries, without a prefix.
compare('ntsc-top6',fixture('ntsc480',h=480,w=720,count=4),720,486,top=6)
compare('ntsc-full486',fixture('ntsc486',h=486,w=720,count=4),720,486)

# Production checkpoint, backwards requests, full raster and diagnostic Bob.
file=D/'height-32.nut'
for scan in ('tff','bff'):
 a,_,_,item,_=render('diagnostic-play-'+scan,file,64,32,scan=scan)
 cfg=D/('diag-'+scan+'.json');out=D/('diag-'+scan+'-result.json');full=D/(scan+'-full.bgra')
 requests=[{'stage':'interlace','frame':2,'bgra':str(full)}, {'stage':'output','frame':2,'raw':str(D/(scan+'-out.raw'))},
           {'stage':'interlace','frame':4,'bob':True,'bgra':str(D/(scan+'-first.bgra'))},
           {'stage':'interlace','frame':5,'bob':True,'bgra':str(D/(scan+'-second.bgra'))},
           {'stage':'output','frame':0,'raw':str(D/(scan+'-back.raw'))}]
 cfg.write_text(json.dumps({'file':str(file),'spec':{'width':64,'height':32,'timescale':25,'scan':scan},'item':item,'requests':requests}))
 run([DG,cfg,out]);meta=json.loads(out.read_text());row=next(x for x in meta[0]['stages'] if x['id']=='interlace')
 assert row['scan']==scan.upper() and row['fps_num']/row['fps_den']==25 and 'Lanczos VLPF' in row['detail'],row
 assert (D/(scan+'-out.raw')).read_bytes()==a[2].tobytes() and (D/(scan+'-back.raw')).read_bytes()==a[0].tobytes()
 bgra=np.frombuffer(full.read_bytes(),np.uint8).reshape(32,64*4)
 for t,label in enumerate(('first','second')):
  parity=t if scan=='tff' else 1-t;expected=bgra[(np.arange(32)//2)*2+parity]
  assert (D/(scan+'-'+label+'.bgra')).read_bytes()==expected.tobytes()
  assert meta[2+t]['field']==('Top' if parity==0 else 'Bottom') and meta[2+t]['fps_num']/meta[2+t]['fps_den']==50
 results.append({'name':'diagnostic-'+scan,'production_raster_and_Bob_equal':True})

(D/'results.json').write_text(json.dumps(results,indent=2)+'\n')
print(f'PASS: {len(results)} Lanczos VLPF geometry/colour/antialias/cadence/Trim/diagnostic scenarios')
