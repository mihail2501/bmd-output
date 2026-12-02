"""Production subtitle rendering: timing, raster geometry, source tracks and diagnostics."""
from pathlib import Path
import sys,json,re,subprocess,copy
import numpy as np
play,diag,engine=map(lambda x:Path(x).resolve(),sys.argv[1:4]);D=Path(sys.argv[4]).resolve();D.mkdir(parents=True,exist_ok=True)
source_root=Path(__file__).resolve().parents[1]
ids={m[1]:int(m[2]) for line in (source_root/'src/resource.h').read_text().splitlines() if (m:=re.match(r'#define\s+(\w+)\s+(\d+)\s*$',line))}
results=[]
def run(args,ok=True):
 p=subprocess.run(list(map(str,args)),capture_output=True,timeout=60)
 if ok and p.returncode:raise RuntimeError(str(args[:2])+': '+p.stderr.decode(errors='replace'))
 return p

def ff(*args):return run(['ffmpeg','-v','error','-y',*args])
def controls(**kw):return {str(ids['IDC_ITEM_'+k]):v for k,v in kw.items()}
def settings(**kw):return {'controls':controls(RESIZE_FILTER=6,DEINTERLACE_FILTER=11,**kw),'source_fps':25,'test_dump_all_frames':True}
def layer(item,n,file,index=0,**kw):
 item=copy.deepcopy(item);item['subtitle%d_index'%n]=index
 item['controls'].update(controls(**{f'SUB{n}_EXTERNAL':file is not None,f'SUB{n}_FONT':'DejaVu Sans',f'SUB{n}_SIZE':'80',**({f'SUB{n}_FILE':str(file)} if file else {}),**{f'SUB{n}_{k}':v for k,v in kw.items()}}));return item
src=D/'source.mkv';ff('-f','lavfi','-i','color=gray:s=320x240:r=25:d=4','-f','lavfi','-i','sine=frequency=440:sample_rate=48000:duration=4','-c:v','ffv1','-c:a','pcm_s16le',src)
srt=D/'timed.srt';srt.write_text('1\n00:00:00,400 --> 00:00:01,000\nAlpha 123\n\n2\n00:00:01,200 --> 00:00:02,000\nBravo\n\n3\n00:00:02,200 --> 00:00:03,400\nCharlie\n',encoding='utf-8')
constant=D/'constant.srt';constant.write_text('1\n00:00:00,000 --> 00:00:10,000\nOOOOOOOO\n',encoding='utf-8')
ass=D/'authored.ass';ass.write_text('''[Script Info]
ScriptType: v4.00+
PlayResX: 320
PlayResY: 240
ScaledBorderAndShadow: yes
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Author,DejaVu Sans,24,&H000000FF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,1,0,7,0,0,0,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.20,0:00:03.60,Author,,0,0,0,,{\\pos(12,6)\\t(0,3000,\\fscx160)}Author
''',encoding='utf-8')
def render(name,item=None,source=src,w=320,h=240,num=25,den=1,sn=1,sd=1,scan='p',seconds=0):
 item=item or settings();cfg=D/(name+'.json');cfg.write_text(json.dumps(item,ensure_ascii=False),encoding='utf-8');prefix=D/name
 p=run([play,source,prefix,w,h,den,num,scan,sn,sd,seconds,'@'+str(cfg)]);stats=json.loads(p.stdout);data=np.frombuffer(Path(str(prefix)+'.uyvy').read_bytes(),np.uint8).reshape(-1,h,w,2).copy();pcm=Path(str(prefix)+'.s16').read_bytes();assert len(data)==stats['frames'];return data,pcm,stats

def visible(frames):return np.any(np.abs(frames[:,:,:,1].astype(np.int16)-126)>35,axis=(1,2))
def bbox(frame):
 ys,xs=np.where(frame[:,:,1]>210);assert len(xs),'No white subtitle';return int(xs.min()),int(ys.min()),int(xs.max()),int(ys.max())
def record(name,**kw):results.append({'name':name,'passed':True,**kw})
base,basepcm,_=render('baseline')
normal=layer(settings(),1,srt);r,pcm,_=render('timed',normal);times=np.arange(len(r))/25
expected=np.zeros(len(r),bool)
for a,b in ((.4,1),(1.2,2),(2.2,3.4)):expected|=(times>=a-1e-7)&(times<b-1e-7)
assert np.array_equal(visible(r),expected),('event timing',np.where(visible(r)!=expected));assert pcm==basepcm;record('srt timing, white/black outline, unchanged PCM',frames=len(r))
# The 2/1080 outline is subpixel at this small test raster.
assert r[15,:,:,1].min()<75 and r[15,:,:,1].max()>230
for delay in (300,-300):
 item=layer(settings(),1,srt,DELAY=str(delay));a,_,_=render('delay'+str(delay),item);e=np.zeros(len(a),bool)
 for lo,hi in ((.4,1),(1.2,2),(2.2,3.4)):e|=(times>=lo+delay/1000-1e-7)&(times<hi+delay/1000-1e-7)
 assert np.array_equal(visible(a),e);record('delay '+str(delay))
for start,end,seek in ((1.001,2.601,0),(.4,3.6,1.441)):
 item=layer(settings(VIDEO_TRIM=True,VIDEO_TRIM_UNIT=1,VIDEO_FROM=str(start),VIDEO_TO=str(end)),1,srt);item['seek']=seek;a,_,stats=render('trim-'+str(start),item);actual=float(np.ceil(max(start,seek)*25-1e-9))/25;assert abs(stats['effective_start']-actual)<1e-10; t=np.arange(len(a))/25+actual;e=np.zeros(len(a),bool)
 for lo,hi in ((.4,1),(1.2,2),(2.2,3.4)):e|=(t>=lo-1e-7)&(t<hi-1e-7)
 assert np.array_equal(visible(a),e),('trim/seek',t,visible(a));record('original subtitle timeline after Trim/Seek',start=start,seek=seek)
# One-millisecond event boundaries survive the in-memory subtitle transport.
fast=D/'fast.mkv';ff('-f','lavfi','-i','color=gray:s=160x120:r=1000:d=0.06','-c:v','ffv1',fast)
precise=D/'precise.srt';precise.write_text('1\n00:00:00,011 --> 00:00:00,019\nX\n')
a,_,_=render('millisecond',layer(settings(),1,precise,SIZE='150'),source=fast,w=160,h=120,num=1000)
assert np.array_equal(np.where(visible(a))[0],np.arange(11,19));record('millisecond precision',visible_frames=list(map(int,np.where(visible(a))[0])))
# UTF paths are literal, including characters meaningful in a filter graph.
weird=D/"субтитры 字幕 '[x],;=.srt";weird.write_text(srt.read_text(),encoding='utf-8');a,_,_=render('literal-path',layer(settings(),1,weird));assert np.array_equal(a,r);record('Unicode / literal punctuation in file paths')
for label,encoding,text,choice in [('1251','cp1251','Привет',1),('1252','cp1252','café déjà',2),('utf16','utf-16','Привет',0)]:
 payload='1\n00:00:00,000 --> 00:00:04,000\n'+text+'\n';encoded=D/(label+'.srt');encoded.write_bytes(payload.encode(encoding));utf=D/(label+'-utf8.srt');utf.write_text(payload,encoding='utf-8');a,_,_=render(label,layer(settings(),1,encoded,ENCODING=choice));b,_,_=render(label+'-reference',layer(settings(),1,utf));assert np.array_equal(a,b),label;record('encoding '+label)
# Forced SRT placement/color/weight cannot be overridden by markup.
marked=D/'marked.srt';marked.write_text('1\n00:00:00,000 --> 00:00:10,000\n{\\an8}<font color="#ff0000"><b>OOOOOOOO</b></font>\n')
a,_,_=render('marked',layer(settings(),1,marked));b,_,_=render('plain',layer(settings(),1,constant));assert np.array_equal(a,b);record('fixed SRT placement and style')
bold,_,_=render('bold',layer(settings(),1,constant,BOLD=True));assert not np.array_equal(bold,b);record('real installed Bold face')
dual=layer(layer(settings(),1,constant),2,constant);a,_,_=render('dual',dual);white=a[0,:,:,1]>210;assert white[:80].any() and white[-80:].any() and not white[80:-80].any();record('independent top / bottom layers')
# Validate proportional rendering in PAL/NTSC, 4:3/16:9, including 486 header.
for active,height,sn,sd in [(active,*mode) for active in (720,704) for mode in ((576,16,15),(576,64,45),(486,9,10),(486,6,5))]:
 width=720
 item=layer(settings(),1,constant,SIZE='48');item['sd_active_pixels']=active
 a,_,_=render(f'sd-{active}-{height}-{sn}',item,w=width,h=height,sn=sn,sd=sd,seconds=1);box=bbox(a[0]);assert a[0,:,:,1].min()<40;work_h=height-6 if height==486 else height;assert abs((box[0]+box[2])/2-(width-1)/2)<1.5
 assert box[3]<height-int(.07*work_h) and box[3]>height-int(.12*work_h)
 if height==486:assert np.all(a[:,:6,:,1]==16)
 if active==704:assert np.all(a[:,:,:8,1]==16) and np.all(a[:,:,-8:,1]==16)
 # Compare corrected glyph proportions with square-pixel render at same height.
 work_sar=sn/sd*work_h/height*width/active;square_w=round(active*work_sar);ref,_,_=render(f'square-{active}-{height}-{sn}',item,w=square_w+(square_w&1),h=work_h,seconds=1);rb=bbox(ref[0]);assert abs((box[2]-box[0]+1)*work_sar-(rb[2]-rb[0]+1))<4
 record('SD aspect correction',active=active,height=height,sar=f'{sn}/{sd}',white_bbox=box)
# Embedded SRT and ASS must match the same external subtitle tracks.
embedded=D/'embedded.mkv';ff('-i',src,'-i',srt,'-i',ass,'-map','0','-map','1:0','-map','2:0','-c','copy','-c:s:0','srt','-c:s:1','ass','-metadata:s:s:0','language=rus','-metadata:s:s:0','title=Primary test',embedded)
embedded_srt,_,_=render('embedded-srt',layer(settings(),1,None,index=2),source=embedded);assert np.array_equal(embedded_srt,r);record('embedded SRT / external equality')
external_ass,_,_=render('external-ass',layer(settings(),1,ass));internal_ass,_,_=render('internal-ass',layer(settings(),1,None,index=3),source=embedded);assert np.array_equal(internal_ass,external_ass);record('embedded ASS / external equality')
# External containers now read cached packets, with exact rendering/PCM parity.
a,pcm,_=render('external-container-srt',layer(settings(),1,embedded,index=2));assert np.array_equal(a,r) and pcm==basepcm;record('external cached container SRT equality / unchanged PCM')
a,_,_=render('external-container-ass',layer(settings(),1,embedded,index=3));assert np.array_equal(a,external_ass);record('external cached container ASS styles')
for delay in (300,-300):
 item=layer(settings(VIDEO_TRIM=True,VIDEO_TRIM_UNIT=1,VIDEO_FROM='0.6',VIDEO_TO='2.8'),1,embedded,index=2,DELAY=str(delay))
 a,pcm,_=render('external-container-trim'+str(delay),item)
 b,bpcm,_=render('external-text-trim'+str(delay),layer(settings(VIDEO_TRIM=True,VIDEO_TRIM_UNIT=1,VIDEO_FROM='0.6',VIDEO_TO='2.8'),1,srt,DELAY=str(delay)))
 assert np.array_equal(a,b) and pcm==bpcm;record('external container Trim/Delay parity',delay=delay)
# Nonzero container origins normalize against the same source timeline.
offset=D/'offset.mkv';ff('-i',embedded,'-map','0','-c','copy','-output_ts_offset','2',offset)
a,_,_=render('offset-srt',layer(settings(),1,None,index=2),source=offset);assert np.array_equal(a,r);record('nonzero container origin')
a,_,_=render('external-offset-srt',layer(settings(),1,offset,index=2));assert np.array_equal(a,r);record('external cached container nonzero origin')
# A uniquely named embedded font must reach libass without installing it.
try:
 from fontTools.ttLib import TTFont
except ImportError:
 TTFont=None
if TTFont:
 font=D/'fixture.ttf';f=TTFont('/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf')
 for n in f['name'].names:
  if n.nameID in (1,4,6,16):n.string='BMDSubtitleFixture'.encode(n.getEncoding(),errors='replace')
 f.save(font);custom=D/'custom.ass';custom.write_text(ass.read_text().replace('DejaVu Sans','BMDSubtitleFixture'))
 attached=D/'attached.mkv';ff('-i',src,'-i',custom,'-map','0','-map','1:0','-c','copy','-attach',font,'-metadata:s:t','mimetype=application/x-truetype-font',attached)
 a,_,_=render('attached',layer(settings(),1,None,index=2),source=attached)
 reference=D/'attached-reference.mkv';ff('-i',attached,'-vf','subtitles='+str(attached),'-map','0:v','-map','0:a','-c:v','ffv1','-c:a','copy',reference)
 b,_,_=render('attached-reference',settings(),source=reference);assert np.array_equal(a,b);record('embedded ASS font attachment')
 a,_,_=render('attached-external',layer(settings(),1,attached,index=2));assert np.array_equal(a,b);record('external cached ASS font attachment')
# Independent reference: burn ASS with FFmpeg before the same Crop/Resize path.
baked=D/'baked.mkv';ff('-i',src,'-vf','subtitles='+str(ass),'-c:v','ffv1','-c:a','copy',baked)
for crop in (0,40):
 item=settings(CROP=bool(crop),CROP_TOP=str(crop));a,_,_=render('ass-crop'+str(crop),layer(item,1,ass));ref,_,_=render('baked-crop'+str(crop),item,source=baked);assert np.array_equal(a,ref),('ASS reference',crop);record('ASS author styles and before-Crop order',crop=crop)
# Seek/Trim does not restart the ASS animation.
full,_,_=render('ass-full',layer(settings(),1,ass));part,_,_=render('ass-seek',layer(settings(VIDEO_TRIM=True,VIDEO_TRIM_UNIT=1,VIDEO_FROM='1.2',VIDEO_TO='2.4'),1,ass));assert np.array_equal(part,full[30:60]);record('ASS animation phase after Trim')
# Diagnostic stages share the production raster, with stable time anchors.
def trace(name,item,requests,source=src,scan='p',num=25,den=1):
 cfg=D/(name+'-diag.json');out=D/(name+'-diag-result.json');cfg.write_text(json.dumps({'file':str(source),'spec':{'width':320,'height':240,'duration':den,'timescale':num,'scan':scan},'item':item,'requests':requests}));run([diag,cfg,out]);return json.loads(out.read_text())
requests=[{'stage':st,'time':.6,'bgra':str(D/('stage-'+st+'.bgra'))} for st in ('source','fit','primary-srt','secondary-srt','output')];requests[-1]['raw']=str(D/'diag-output.raw');meta=trace('stages',dual,requests);assert (D/'diag-output.raw').read_bytes()==render('dual-reference',dual)[0][15].tobytes()
stages=[s['id'] for s in meta[-1]['stages']];assert stages.index('fit')<stages.index('primary-srt')<stages.index('secondary-srt')<stages.index('output')
assert all('margin 8%' in meta[-1]['stages'][stages.index(stage)]['detail'] for stage in ('primary-srt','secondary-srt'))
for m in meta:assert abs(m['anchor']-.6)<1e-7
record('diagnostic output / stage ordering / anchors')
external_dual=layer(layer(settings(),1,embedded,index=2),2,embedded,index=2);raw=D/'external-container-diag.raw';trace('external-container',external_dual,[{'stage':'output','time':.6,'raw':str(raw)}]);assert raw.read_bytes()==render('external-container-dual',external_dual)[0][15].tobytes();record('diagnostic external container cache / two layers')
# All interlace variants, NTSC placement and logo use the common renderer.
for method in range(5):
 item=layer(settings(INTERLACE_FILTER=method),1,srt);a,_,_=render('interlace'+str(method),item,scan='tff');path=D/('interlace'+str(method)+'.raw');m=trace('interlace'+str(method),item,[{'frame':15,'raw':str(path)}],scan='tff');assert path.read_bytes()==a[15].tobytes();record('interlaced shared raster',method=method)
# Telecine must keep cadence and diagnostic agreement after the subtitle clock.
for name,rate,num,den,pattern in [('ntsc','24000/1001',30000,1001,'23'),('60','24',30,1,'23'),('euro','24',25,1,'222222222223'),('25to60','25',30,1,'23232')]:
 film=D/('film-'+name+'.mkv');ff('-f','lavfi','-i',f'color=gray:s=320x240:r={rate}:d=1.2','-c:v','ffv1',film)
 item=layer(settings(),1,constant);a,_,st=render('telecine-'+name,item,source=film,scan='tff',num=num,den=den);assert st['telecine']==pattern
 path=D/('telecine-'+name+'.raw');trace('telecine-'+name,item,[{'frame':5,'raw':str(path)}],source=film,scan='tff',num=num,den=den);assert path.read_bytes()==a[5].tobytes();record('telecine with subtitles',pattern=pattern)
# Logo is after both subtitle layers and may deliberately cover them.
import struct,zlib
def chunk(tag,payload):return struct.pack('>I',len(payload))+tag+payload+struct.pack('>I',zlib.crc32(tag+payload)&0xffffffff)
logo=D/'cover.png';logo.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',320,240,8,6,0,0,0))+chunk(b'IDAT',zlib.compress((b'\0'+bytes((0,0,255,255))*320)*240))+chunk(b'IEND',b''))
item=settings(LOGO=True,LOGO_FILE=str(logo),LOGO_X='0',LOGO_Y='0');a,_,_=render('logo-subs',layer(layer(item,1,constant),2,constant));b,_,_=render('logo-only',item);assert np.array_equal(a,b);record('Logo after both subtitles')
mixed=layer(layer(settings(),1,ass),2,constant);meta=trace('mixed',mixed,[{'stage':'output','time':.6}]);names=[s['id'] for s in meta[0]['stages']];assert names.index('primary-ass')<names.index('resize')<names.index('secondary-srt');record('ASS primary + SRT secondary stage order')
# GUI engine validation / virtual playback / diagnostic API must keep layers.
def api(name,q):
 path=D/(name+'-api.json');path.write_text(json.dumps(q));return json.loads(run([engine,path]).stdout)
probe=api('probe',{'action':'query','request':{'op':'probe','file':str(embedded)}});assert probe['ok'] and probe['hardware_calls']==0
assert any(s.get('title')=='Primary test' for s in probe['data']['streams'])
for name,item,source,expected in [('valid',normal,src,True),('secondary-ass',layer(settings(),2,ass),src,False),('missing-track',layer(settings(),1,None,index=99),src,False),('missing-file',layer(settings(),1,D/'missing.srt'),src,False),('off',layer(settings(),1,D/'missing.srt',index=-2),src,True)]:
 item=copy.deepcopy(item);item['file']=str(source);res=api('validate-'+name,{'action':'query','request':{'op':'validate','item':item}});assert res['ok']==expected,(name,res);assert res['hardware_calls']==0;record('engine validation '+name)
mode={'width':320,'height':240,'duration':1,'timescale':25,'scan':'progressive'};item=copy.deepcopy(dual);item.update(file=str(src),mode_spec=mode,aspect='auto');item['controls'].update(controls(AUDIO_EXTERNAL=True,AUDIO_FILE='missing.wav',AUDIO_DELAY='not a number'))
api_image=D/'api.bgra';res=api('diagnostic',{'action':'diagnostic','request':{'item':item,'stage':'output','time':.6},'bgra':str(api_image)});assert res['ok'] and res['hardware_calls']==0 and res['calls']==1;assert 'secondary-srt' in [s['id'] for s in res['meta']['stages']];assert api_image.read_bytes()==(D/'stage-output.bgra').read_bytes();record('diagnostic API keeps subtitles, ignores unrelated audio')
res=api('cancel',{'action':'diagnostic','request':{'item':item,'stage':'output','frame':1000},'cancel_after_checks':20});assert res.get('cancelled') and res['calls']==0;record('diagnostic cancellation')
virtual=layer(settings(),1,constant);virtual.update(file=str(src),device=-2,mode=int.from_bytes(b'palp','big'),aspect='4:3');res=api('virtual',{'item':virtual,'stop_after_frames':2});assert res['code']==0 and res['frames']>=1 and res['hardware_calls']==0;record('virtual playback with subtitles')
# Explicitly unsupported codecs are not silently rendered as other formats.
subsource=D/'unsupported.mkv';ff('-i',src,'-i',srt,'-map','0','-map','1:0','-c','copy','-c:s','webvtt',subsource)
invalid=layer(settings(),1,None,index=2);invalid['file']=str(subsource);res=api('unsupported',{'action':'query','request':{'op':'validate','item':invalid}});assert not res['ok'];record('unsupported format rejected')
(D/'summary.json').write_text(json.dumps({'scenarios':len(results),'results':results},indent=2));print('PASS:',len(results),'subtitle integration scenarios')
