"""PNG at literal output coordinates: pixels/alpha, stock FFmpeg fields and assets."""
from pathlib import Path
from fractions import Fraction
import json,subprocess,sys,struct,zlib,hashlib,re

checker=Path(sys.argv[1]).resolve();virtual=Path(sys.argv[2]).resolve();d=Path(sys.argv[3]).resolve();d.mkdir(parents=True,exist_ok=True)
rows=[]
def ff(*args):return subprocess.check_output(['ffmpeg','-hide_banner','-loglevel','error','-y',*map(str,args)],timeout=30)
def png(path,w,h,rgba):
    def chunk(tag,data):return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data)&0xffffffff)
    data=b''.join(b'\0'+b''.join(bytes(rgba(x,y)) for x in range(w)) for y in range(h))
    path.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',w,h,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(data))+chunk(b'IEND',b''))
white=d/'white.png';png(white,3,3,lambda x,y:(255,255,255,255))
alpha=d/'alpha.png';png(alpha,5,5,lambda x,y:(255,255,255,(0,64,128,192,255)[x]))
clear=d/'clear.png';png(clear,5,3,lambda x,y:(220,30,170,0))
color=d/"标志 logo,'[x]:.png";png(color,7,5,lambda x,y:(x*35,y*50,180,(x+y)*23))
large=d/'large.png';png(large,73,55,lambda x,y:(255,255,255,255))
def encoded_png(path,color_type,depth,pixels,extra=()):
    def chunk(tag,data):return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data)&0xffffffff)
    path.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',3,3,depth,color_type,0,0,0))+
        b''.join(chunk(tag,value) for tag,value in extra)+chunk(b'IDAT',zlib.compress(b''.join(b'\0'+row for row in pixels)))+chunk(b'IEND',b''))
rgb=d/'rgb.png';encoded_png(rgb,2,8,[bytes((255,255,255))*3 for _ in range(3)],[(b'pHYs',struct.pack('>IIB',3779,7558,1))])
palette=d/'palette.png';encoded_png(palette,3,8,[bytes((0,1,2)) for _ in range(3)],[(b'PLTE',bytes((255,255,255,255,0,0,0,255,0))),(b'tRNS',bytes((0,128,255)))])
gray_alpha=d/'gray_alpha.png';encoded_png(gray_alpha,4,8,[bytes((255,0,255,128,255,255)) for _ in range(3)])
gray16=d/'gray16.png';encoded_png(gray16,0,16,[struct.pack('>HHH',0,32768,65535) for _ in range(3)])
rgba16=d/'rgba16.png';encoded_png(rgba16,6,16,[b''.join(struct.pack('>HHHH',65535,y*32767,20000,x*32767) for x in range(3)) for y in range(3)])
source=d/'source.mkv';ff('-f','lavfi','-i','color=black:s=32x32:r=50:d=0.4','-f','lavfi','-i','sine=frequency=1000:sample_rate=48000:duration=0.4',
    '-c:v','ffv1','-colorspace','smpte170m','-color_range','tv','-c:a','pcm_s16le','-shortest',source)
colored=d/'color_source.mkv';ff('-f','lavfi','-i',"nullsrc=s=32x32:r=50:d=0.4,format=yuv422p,geq=lum='16+mod(X*31+Y*7,220)':cb='16+mod(X*61+Y*41,224)':cr='16+mod(X*17+Y*91,224)'",'-c:v','ffv1','-colorspace','smpte170m','-color_range','tv',colored)

def run(name,logo=None,x=0,y=0,w=32,h=32,rate=25,scan='p',controls=None,path=source,dump=True,**extra):
    rate=Fraction(rate);out=d/name;cfg=out.with_suffix('.json')
    c={1232:6,1236:11,**(controls or {})}
    if logo is not None:c.update({1260:True,1262:str(logo),1265:str(x),1268:str(y)})
    cfg.write_text(json.dumps({'controls':{str(k):v for k,v in c.items()},'test_dump_all_frames':dump,**extra}))
    p=subprocess.run([str(checker),str(path),str(out),str(w),str(h),str(rate.denominator),str(rate.numerator),scan,'1','1','0','@'+str(cfg)],capture_output=True,text=True,timeout=30)
    if p.returncode:raise RuntimeError(name+': '+p.stderr)
    result=json.loads(p.stdout);pixels=out.with_suffix('.uyvy').read_bytes();pcm=out.with_suffix('.s16').read_bytes()
    assert len(pixels)==(result['frames'] if dump else 1)*w*h*2 and len(pcm)==result['audio_sample_frames']*4,result
    rows.append({'name':name,**result});return pixels,pcm,result,out

def reference(base,logo,x,y,w,h,rate=25):
    shift=x%2;matrix='bt601' if w<=720 and h<=576 else 'bt709'
    graph=f"[0:v]format=yuv422p[b];[1:v]format=rgba,pad=w='ceil((iw+{shift})/2)*2':h=ih:x={shift}:y=0:color=black@0,scale=iw:ih:out_color_matrix={matrix}:out_range=tv,format=yuva422p[l];[b][l]overlay=x={x-shift}:y={y}:format=yuv422:alpha=straight:eof_action=repeat:repeatlast=1:shortest=0,format=uyvy422[v]"
    return ff('-f','rawvideo','-pixel_format','uyvy422','-video_size',f'{w}x{h}','-framerate',str(rate),'-i',base.with_suffix('.uyvy'),'-i',logo,
        '-filter_complex',graph,'-map','[v]','-an','-fps_mode','passthrough','-f','rawvideo','-')

baseline,base_pcm,base_r,base_out=run('baseline')
for x,y in ((0,0),(1,1),(3,5),(30,30),(31,31),(32,0),(0,32),(8192,8192)):
    pix,pcm,r,out=run(f'white_{x}_{y}',white,x,y)
    assert pcm==base_pcm and r['frames']==base_r['frames'],r
    assert pix==reference(base_out,white,x,y,32,32),('FFmpeg pixels differ',x,y)
    first=pix[:32*32*2]
    for py in range(32):
        for px in range(32):assert first[(py*32+px)*2+1]==(235 if x<=px<x+3 and y<=py<y+3 else 16),(x,y,px,py)
    assert all(pix[k:k+2048]==first for k in range(0,len(pix),2048)),'Static PNG disappears after its only frame'
for logo in (alpha,color,large,rgb,palette,gray_alpha,gray16,rgba16):
    pix,pcm,r,_=run('png_'+logo.stem.replace(':','_'),logo,3,5)
    assert pix==reference(base_out,logo,3,5,32,32) and pcm==base_pcm,r
# Transparent PNG must leave high-frequency original luma AND chroma bit-exact.
plain,_,_,_=run('color_baseline',path=colored)
pix,_,_,_=run('transparent_color',clear,3,5,path=colored);assert pix==plain,'Transparent logo alters the video'
pix,_,_,_=run('disabled_stale',controls={1260:False,1262:'absent.png',1265:'unused',1268:'unused'},path=colored);assert pix==plain
# The logo never follows source Crop, Resize or Fit.
for fit in (0,1,2):
    pix,_,_,_=run('resize_fit_'+str(fit),white,3,5,w=64,h=48,controls={1232:0,1234:fit,1241:True,1243:'4',1246:'2',1249:'4',1252:'2'})
    first=pix[:64*48*2]
    assert sum(first[i]==235 for i in range(1,len(first),2))==9
    assert all(first[(py*64+px)*2+1]==235 for py in range(5,8) for px in range(3,6))
# Working 480 + six reserved top lines: full-output coordinates, including Y=0.
pixels,_,_,_=run('active_704_logo_at_raster_origin',white,0,5,w=720,h=576,sd_active_pixels=704)
row=pixels[(5*720)*2:(6*720)*2]
assert row[1:16:2]==bytes([235]*3+[16]*5),'704 mode moved the logo away from its output X coordinate'
for scan in ('p','tff','bff'):
    _,pcm0,r0,out0=run('ntsc_baseline_'+scan,w=720,h=486,rate=Fraction(30000,1001),scan=scan)
    for y in (0,5,6,484):
        pix,pcm,r,_=run(f'ntsc_{scan}_{y}',white,3,y,w=720,h=486,rate=Fraction(30000,1001),scan=scan)
        assert pix==reference(out0,white,3,y,720,486,Fraction(30000,1001)),(scan,y)
        assert pcm==pcm0 and r['frames']==r0['frames']
# Native field filters include the logo, not a later progressive-only overlay.
for scan in ('tff','bff'):
    for choice,lowpass in enumerate(('off','linear','complex')):
        pix,_,r,_=run(f'fields_{scan}_{choice}',white,3,5,scan=scan,controls={1238:choice})
        graph="[0:v]fps=50,format=yuv422p[b];[1:v]format=rgba,pad=4:3:1:0:color=black@0,scale=iw:ih:out_color_matrix=bt601:out_range=tv,format=yuva422p[l];[b][l]overlay=2:5:format=yuv422:alpha=straight:eof_action=repeat:repeatlast=1:shortest=0,setfield=prog,interlace=scan="+scan+':lowpass='+lowpass+',format=uyvy422[v]'
        expected=ff('-i',source,'-i',white,'-filter_complex',graph,'-map','[v]','-an','-fps_mode','passthrough','-f','rawvideo','-')
        assert pix==expected,(scan,choice)
    pix,_,r,_=run('alt_'+scan,white,3,5,scan=scan,controls={1238:3})
    prog,_,_,_=run('alt_prog_'+scan,white,3,5,rate=50)
    expected=bytearray();stride=64;size=2048
    for i in range(0,len(prog)//size-1,2):
        pair=bytearray(size)
        for index,parity in ((i,0 if scan=='tff' else 1),(i+1,1 if scan=='tff' else 0)):
            f=prog[index*size:(index+1)*size]
            for y in range(parity,32,2):
                for x in range(stride):pair[y*stride+x]=(f[max(0,y-1)*stride+x]+2*f[y*stride+x]+f[min(31,y+1)*stride+x]+2)//4
        expected+=pair
    assert pix==expected,('Alt fields',scan)
# Off + woven input: fieldorder adjusts the video before the logo coordinates.
woven=d/'woven.mkv';ff('-i',source,'-vf','interlace=scan=tff:lowpass=off','-c:v','ffv1','-field_order','tt',woven)
_,_,_,out0=run('woven_bff_baseline',scan='bff',path=woven)
pix,_,_,_=run('woven_bff_logo',white,3,5,scan='bff',path=woven);assert pix==reference(out0,white,3,5,32,32)
# Automatic telecine also includes the static logo and preserves PCM/time.
film=d/'film.nut';ff('-f','lavfi','-i','color=black:s=32x32:r=24000/1001:d=0.5','-c:v','ffv1',film)
_,pcm0,r0,out0=run('film_baseline',path=film,rate=Fraction(30000,1001),scan='tff')
pix,pcm,r,_=run('film_logo',white,3,5,path=film,rate=Fraction(30000,1001),scan='tff')
assert r['telecine']=='23' and pix==reference(out0,white,3,5,32,32,Fraction(30000,1001)) and pcm==pcm0
# Seek/Trim keep a static logo from the first emitted frame; no timing/audio drift.
_,pcm0,r0,out0=run('seek_baseline',seek=.2)
pix,pcm,r,_=run('seek_logo',white,3,5,seek=.2);assert pix==reference(out0,white,3,5,32,32) and pcm==pcm0 and r['frames']==r0['frames']
# HD uses BT.709 conversion for the PNG and preserves the 59.94p timeline.
_,pcm0,r0,out0=run('hd_5994_baseline',path=colored,w=1280,h=720,rate=Fraction(60000,1001),dump=False)
pix,pcm,r,_=run('hd_5994_logo',color,3,5,path=colored,w=1280,h=720,rate=Fraction(60000,1001),dump=False)
assert pix==reference(out0,color,3,5,1280,720,Fraction(60000,1001)) and pcm==pcm0 and r['frames']==r0['frames']
# A native 486-line source has no six-row prefix, including when Logo is on.
native486=d/'native486.mkv';ff('-f','lavfi','-i',"nullsrc=s=720x486:r=50:d=0.2,format=yuv422p,geq=lum='16+mod(Y,220)':cb=128:cr=128",'-c:v','ffv1','-color_range','tv','-colorspace','smpte170m',native486)
_,pcm0,r0,out0=run('native486_baseline',path=native486,w=720,h=486,dump=False)
pix,pcm,r,_=run('native486_logo',white,3,5,path=native486,w=720,h=486,dump=False)
assert pix==reference(out0,white,3,5,720,486) and pcm==pcm0 and r['frames']==r0['frames']
# Validate failures and the real GUI engine API, with no hardware available.
bad=d/'bad.png';bad.write_bytes(b'not a PNG file at all...........')
truncated=d/'truncated.png';truncated.write_bytes(white.read_bytes()[:35])
oversized=d/'oversized.png';data=bytearray(white.read_bytes());data[16:20]=struct.pack('>I',9000);oversized.write_bytes(data)
def api(name,request):
    path=d/(name+'.json');path.write_text(json.dumps(request));p=subprocess.run([str(virtual),str(path)],capture_output=True,text=True,check=True,timeout=15)
    value=json.loads(p.stdout);rows.append({'name':name,**value});return value
controls={'1232':6,'1236':11,'1260':True,'1262':str(white),'1265':'3','1268':'5'}
item={'file':str(source),'device':-2,'mode':0x68703530,'mode_name':'720p50','controls':controls,'playlist_row':4}
valid=api('validate_valid',{'action':'query','request':{'op':'validate','item':item}});assert valid['ok'] and 'overlay=' in valid['data']
for name,change in [('empty',{'1262':''}),('missing',{'1262':str(d/'absent.png')}),('not_png',{'1262':str(bad)}),('truncated',{'1262':str(truncated)}),('oversized',{'1262':str(oversized)}),('negative',{'1265':'-1'}),('fractional',{'1268':'0.5'}),('coordinate_range',{'1265':'8193'})]:
    invalid={**item,'controls':{**controls,**change}}
    result=api('validate_'+name,{'action':'query','request':{'op':'validate','item':invalid}})
    assert not result['ok'] and result['hardware_calls']==0,result
v=api('virtual_logo',{'item':item});assert v['code']==0 and v['frames']==20 and v['hardware_calls']==0 and 'Logo PNG:' in v['log'],v
frame=bytearray(bytes((128,16,128,16))*(1280*720//2))
for y in range(5,8):
    for x in range(3,6):frame[(y*1280+x)*2+1]=235
hashval=14695981039346656037
for byte in frame:hashval=((hashval^byte)*1099511628211)&0xffffffffffffffff
assert v['first_hash']==str(hashval),'Preview callback lacks the output logo'
v=api('virtual_missing_logo',{'item':{**item,'controls':{**controls,'1262':str(d/'absent.png')}}});assert v['code']!=0 and v['frames']==0 and 'Playlist row 4' in v['log']
(d/'results.json').write_text(json.dumps(rows,indent=2)+'\n')
print('PASS:',len(rows),'logo cases: exact coordinates/odd X, alpha, clipping, NTSC header, native/alt fields, telecine, PCM, paths and virtual GUI API')
