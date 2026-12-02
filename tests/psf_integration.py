"""Weave/PsF: colour preparation without changing source Y, cadence or audio.
Usage: psf_integration.py media-check diagnostic-check scratch [user.mpg]
"""
from pathlib import Path
from fractions import Fraction
import subprocess,json,sys,array
P=Path(sys.argv[1]).resolve();DG=Path(sys.argv[2]).resolve();D=Path(sys.argv[3]).resolve();D.mkdir(parents=True,exist_ok=True);rows=[]
sample=Path(sys.argv[4]).resolve() if len(sys.argv)>4 else None

def run(args):
 p=subprocess.run(list(map(str,args)),capture_output=True,timeout=90)
 assert p.returncode==0,(str(args[0]),p.stderr.decode(errors='replace'));return p.stdout

def ff(*a):return run(['ffmpeg','-nostdin','-v','error','-filter_threads','2','-filter_complex_threads','2','-y',*a])

def render(tag,file,w,h,rate=25,scan='p',extra=None,dump=True):
 rate=Fraction(rate);cfg=D/(tag+'.json');out=D/tag
 cfg.write_text(json.dumps({'controls':{'1232':6,'1234':1,'1236':12,**{str(k):v for k,v in (extra or {}).items()}},'test_dump_all_frames':dump}))
 meta=json.loads(run([P,file,out,w,h,rate.denominator,rate.numerator,scan,1,1,0,'@'+str(cfg)]));data=out.with_suffix('.uyvy').read_bytes();pcm=out.with_suffix('.s16').read_bytes()
 assert meta['frames']>0 and len(data)==w*h*2*(meta['frames'] if dump else 1),meta
 assert meta['audio_sample_frames']==meta['frames']*48000*rate.denominator//rate.numerator,meta
 return data,pcm,meta

def reference(file,chain,count=None):
 args=['-i',file,'-an','-vf',chain,'-fps_mode','passthrough','-pix_fmt','uyvy422']
 if count:args+=['-frames:v',count]
 return ff(*args,'-f','rawvideo','-')

def trace(tag,file,s,requests):
 q=D/(tag+'-diag.json');r=D/(tag+'-result.json');q.write_text(json.dumps({'file':str(file),'spec':s,'requests':requests}));run([DG,q,r]);return json.loads(r.read_text())

def fixture(tag,h,order,fmt='yuv420p',full=False):
 w=64;frames=6;deep='10' in fmt;shift=2 if deep else 0
 raw=D/(tag+'.raw');file=D/(tag+'.mkv');data=bytearray()
 for n in range(frames):
  if fmt=='bgr0':
   data+=bytes(v for y in range(h) for x in range(w) for v in (48+(x+y+n)%128,64+(y+n)%128,80+(x+n)%128,255));continue
  a=array.array('H' if deep else 'B')
  a.extend(((64+(x*7+y*19+n*23)%128)<<shift)+((x+y+n)%4 if deep else 0) for y in range(h) for x in range(w))
  cw=w if '444' in fmt else w//2;ch=h//2 if '420' in fmt else h
  a.extend((48 if y%2==0 else 208)<<shift for y in range(ch) for x in range(cw))
  a.extend((208 if y%2==0 else 48)<<shift for y in range(ch) for x in range(cw))
  if deep and sys.byteorder!='little':a.byteswap()
  data+=a.tobytes()
 raw.write_bytes(data)
 ff('-f','rawvideo','-pixel_format',fmt,'-video_size',f'{w}x{h}','-framerate',25,'-i',raw,'-c:v','ffv1','-field_order','tt' if order=='tff' else 'bb','-color_range','pc' if full else 'tv','-colorspace','smpte170m',file)
 return file

def prep(h,fmt,full=False):
 if '420' not in fmt:return 'setfield=prog'
 extra=(-h)%4;edge=f'pad=iw:{h+extra}:0:0,fillborders=bottom={extra}:mode=reflect,' if extra else ''
 target='yuv422p10le' if '10' in fmt else 'yuv422p'
 return edge+f'scale=iw:ih:interl=-1:flags=bicubic:out_range={"full" if full else "limited"},format={target}'+(f',crop=iw:{h}:0:0:exact=1' if extra else '')+',setfield=prog'

def tail(rate=25,resize='bilinear',w='iw',h='ih'):
 return f'fps={rate}:start_time=0:round=near,scale={w}:{h}:flags={resize}:out_color_matrix=bt601:out_range=tv,format=yuv422p,format=uyvy422'

for fmt,heights in [('yuv420p',(32,480,486,576)),('yuv420p10le',(32,486)),('yuv422p',(32,486)),('yuv422p10le',(32,486)),('yuv444p',(32,486)),('bgr0',(32,486))]:
 for height in heights:
  for order in ('tff','bff'):
   tag=f'{fmt}-{height}-{order}';file=fixture(tag,height,order,fmt);prepared=prep(height,fmt);pairs=[]
   for rate in (25,50):
    data,pcm,m=render(tag+'-'+str(rate),file,64,height,rate);expected=reference(file,prepared+','+tail(rate));assert data==expected,(tag,rate)
    assert m['frames']==6*(rate//25) and not m['telecine'],m
    before=m['filter'].split('setfield=prog,')[0]
    if '420' not in fmt:assert 'scale=' not in before,(tag,m['filter'])
    if '420p10' in fmt:assert 'format=yuv422p10le' in before,m['filter']
    pairs.append((data,pcm));rows.append({'name':tag+'-'+str(rate),'reference_equal':True,'frames':m['frames']})
   size=64*height*2
   for i in range(6):assert pairs[1][0][2*i*size:(2*i+1)*size]==pairs[1][0][(2*i+1)*size:(2*i+2)*size]==pairs[0][0][i*size:(i+1)*size]
   assert pairs[0][1]==pairs[1][1]
   # Compare Y with a direct progressive interpretation through an upscale.
   # Early 10 -> 8 bit conversion would lose source low bits before Lanczos.
   for full in ((False,True) if height==32 and '420' in fmt else (False,)):
    source=file if not full else fixture(tag+'-full',height,order,fmt,True)
    data,pcm,m=render(tag+'-up-'+str(full),source,128,96,50,extra={1232:0})
    expected=reference(source,prep(height,fmt,full)+','+tail(50,'lanczos',128,96));assert data==expected,(tag,'up',full)
    native=reference(source,'setfield=prog,'+tail(50,'lanczos',128,96));assert data[1::2]==native[1::2],(tag,'Y changed',full)
    rows.append({'name':tag+'-up-'+str(full),'Y_identical_to_full_frame_scaling':True})

# Explicit Progressive retains existing bypass behaviour, including saved PsF.
file=D/'yuv420p-32-tff.mkv'
a,pa,ma=render('override-psf',file,64,32,50,extra={1212:1});b,pb,mb=render('override-off',file,64,32,50,extra={1212:1,1236:11});assert a==b and pa==pb and 'interl=-1' not in ma['filter'];rows.append({'name':'explicit-progressive-bypass'})
# Crop is applied to the prepared full-height colour grid, including 2 mod4 and
# odd start positions. Counts and audio stay on the original frame timeline.
for top in (1,2):
 a,pcm,m=render('crop-'+str(top),file,60,28,50,extra={1241:True,1243:'2',1246:str(top),1249:'2',1252:str(4-top)})
 expected=reference(file,prep(32,'yuv420p')+f',crop=60:28:2:{top}:exact=1,'+tail(50));assert a==expected
 rows.append({'name':'crop-top-'+str(top),'reference_equal':True})
# Normal output assembly and cadence selection follow the restored 25p rate.
for order in ('tff','bff'):
 a,pcm,m=render('reinterlace-'+order,file,64,32,25,scan=order)
 expected=reference(file,prep(32,'yuv420p')+',fps=50:start_time=0:round=near,scale=iw:ih:flags=bilinear:out_color_matrix=bt601:out_range=tv,format=yuv422p,setfield=prog,interlace=scan='+order+':lowpass=off,format=uyvy422');assert a==expected
 rows.append({'name':'ordinary-output-'+order})
 a,pcm,m=render('telecine-'+order,file,64,32,30,scan=order);assert m['telecine']=='23232',m
 expected=reference(file,prep(32,'yuv420p')+',fps=25:start_time=0:round=near,scale=iw:ih:flags=bilinear:out_color_matrix=bt601:out_range=tv,format=yuv422p,telecine=first_field='+('top' if order=='tff' else 'bottom')+':pattern=23232,format=uyvy422');assert a==expected
 rows.append({'name':'normal-telecine-'+order,'pattern':m['telecine']})
# A mixed stream tests actual per-frame flags, including a progressive first
# frame; this must not force one chroma interpretation on the whole stream.
for first in ('tff','prog'):
 second='prog' if first=='tff' else 'tff';mixed=D/('mixed-'+first+'.mkv');elementary=D/('mixed-'+first+'.m2v')
 parts=[]
 for scan in (first,second):
  part=D/('part-'+scan+'.m2v')
  ff('-i',file,'-vf','setfield='+scan,'-an','-c:v','mpeg2video','-g',1,'-bf',0,'-q:v',2,'-flags','+ilme+ildct' if scan=='tff' else '-ilme-ildct','-top',1 if scan=='tff' else -1,'-f','mpeg2video',part)
  parts.append(part.read_bytes())
 elementary.write_bytes(b''.join(parts))
 # Supply an explicit container timeline; raw MPEG ES begins with generated
 # decoder PTS rather than a container start_time. This test isolates flags.
 ff('-fflags','+genpts','-i',elementary,'-c:v','copy',mixed)
 flags=json.loads(run(['ffprobe','-v','error','-select_streams','v:0','-show_frames','-show_entries','frame=interlaced_frame','-of','json',mixed]))['frames'];assert {f['interlaced_frame'] for f in flags}=={0,1},flags
 a,pcm,m=render('mixed-out-'+first,mixed,64,32,25);expected=reference(mixed,prep(32,'yuv420p')+','+tail());assert a==expected
 for forced in (0,1):assert a!=reference(mixed,f'scale=iw:ih:interl={forced}:flags=bicubic:out_range=limited,format=yuv422p,setfield=prog,'+tail())
 rows.append({'name':'mixed-first-'+first,'per_frame_flags_followed':True})
# The real diagnostic session must show original Source and a full-height 25p
# Weave stage; Bob is unavailable after it. Output matches production frames.
for tag,height in (('yuv420p-32-tff',32),('yuv420p10le-486-bff',486)):
 file=D/(tag+'.mkv');requests=[{'stage':'source','frame':2},{'stage':'deinterlace','frame':2,'bob':True},{'stage':'output','frame':4,'raw':str(D/(tag+'-diag.raw'))}]
 meta=trace('diag-'+tag,file,{'width':64,'height':height,'timescale':50,'deinterlace':'weave-psf'},requests)
 row=next(r for r in meta[1]['stages'] if r['id']=='deinterlace');assert row['width']==64 and row['height']==height and row['fps_num']/row['fps_den']==25 and row['scan']=='Prog.',row
 assert not meta[1]['bob'] and not meta[1]['bob_available'] and any('Weave (PsF)' in r['detail'] for r in meta[1]['stages'])
 data=(D/(tag+'-50.uyvy')).read_bytes();size=64*height*2;assert Path(requests[2]['raw']).read_bytes()==data[4*size:5*size]
 rows.append({'name':'diagnostic-'+tag,'full_raster_25p':True})
if sample:
 # Process the whole MPEG-2/AC-3 clip without dumping hundreds of large frames.
 # Compare PCM to unchanged Off at the same output rate, then verify the frame72
 # neighbourhood with crop/upscale, fractional trim and diagnostic checkpoints.
 for rate in (25,50):
  a,pcm,m=render('user-all-'+str(rate),sample,720,576,rate,dump=False)
  b,old_pcm,old=render('user-off-'+str(rate),sample,720,576,rate,extra={1236:11},dump=False)
  assert m['frames']==170*(rate//25) and pcm==old_pcm,(m,old)
  assert a==reference(sample,prep(576,'yuv420p')+','+tail(rate),1)
  rows.append({'name':'user-full-'+str(rate),'frames':m['frames'],'PCM_identical_to_Off':True})
 c={1254:True,1259:1,1256:'2.83',1258:'3.12',1241:True,1243:'8',1246:'78',1249:'8',1252:'74',1232:0}
 a,pcm,m=render('user-trim-up',sample,1280,720,50,extra=c);assert abs(m['effective_start']-2.84)<1e-9,m
 chain='trim=start=2.84:end=3.12,setpts=PTS-2.84/TB,'+prep(576,'yuv420p')+',crop=704:424:8:78:exact=1,fps=50:start_time=0:round=near,scale=1280:720:flags=lanczos:out_color_matrix=bt709:out_range=tv,format=yuv422p,format=uyvy422'
 assert a==reference(sample,chain)
 _,old_pcm,_=render('user-trim-up-off',sample,1280,720,50,extra={**c,1236:11});assert pcm==old_pcm
 q=[{'stage':'deinterlace','frame':71,'bob':True},{'stage':'output','frame':142,'raw':str(D/'user-diag.raw')}]
 meta=trace('user-diag',sample,{'width':720,'height':576,'timescale':50,'deinterlace':'weave-psf'},q)
 assert meta[0]['frame']==71 and not meta[0]['bob'];r=next(r for r in meta[0]['stages'] if r['id']=='deinterlace');assert r['scan']=='Prog.' and r['fps_num']/r['fps_den']==25
 wanted=reference(sample,prep(576,'yuv420p')+',fps=50:start_time=0:round=near,scale=iw:ih:flags=bilinear:out_color_matrix=bt601:out_range=tv,format=yuv422p,format=uyvy422,select=eq(n\\,142)',1)
 assert Path(q[1]['raw']).read_bytes()==wanted
 rows.append({'name':'user-frame72-Trim-Crop-upscale-diagnostic','effective_trim_from':m['effective_start'],'PCM_identical_to_Off':True})
(D/'results.json').write_text(json.dumps(rows,indent=2)+'\n');print('PASS:',len(rows),'Weave/PsF native colour/depth/range/cadence/Crop/diagnostic scenarios')
