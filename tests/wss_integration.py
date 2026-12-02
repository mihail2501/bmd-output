"""Exercise the production WSS raster through playback, checkpoints and GUI API."""
from pathlib import Path
import sys,json,subprocess,re,struct,zlib
import numpy as np
play,diag,api=map(lambda x:Path(x).resolve(),sys.argv[1:4]);D=Path(sys.argv[4]).resolve();D.mkdir(parents=True,exist_ok=True);results=[]
header=(Path(__file__).parents[1]/'src/resource.h').read_text()
ids={k:int(v) for k,v in re.findall(r'^#define\s+IDC_ITEM_(\w+)\s+(\d+)\s*$',header,re.M)}
def run(args,ok=True):
 p=subprocess.run(list(map(str,args)),capture_output=True,timeout=60)
 if ok and p.returncode:raise RuntimeError(p.stderr.decode(errors='replace'))
 return p

def ff(*args):return run(['ffmpeg','-v','error','-y',*args])
src=D/'source.mkv';ff('-f','lavfi','-i','testsrc2=size=160x120:rate=50:duration=0.32','-f','lavfi','-i','sine=frequency=440:sample_rate=48000:duration=0.32','-c:v','ffv1','-c:a','pcm_s16le',src)
woven=D/'woven.mkv';ff('-i',src,'-vf','interlace=scan=tff:lowpass=off','-field_order','tt','-c:v','ffv1','-c:a','copy',woven)
film=D/'film24.mkv';ff('-f','lavfi','-i','testsrc2=size=160x120:rate=24:duration=1.2','-c:v','ffv1',film)
def chunk(tag,data):return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data)&0xffffffff)
logo=D/'top.png';logo.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',32,12,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(b''.join(b'\0'+bytes((255,255,255,255))*32 for _ in range(12))))+chunk(b'IEND',b''))
ass=D/'top.ass';ass.write_text('''[Script Info]
ScriptType: v4.00+
PlayResX: 160
PlayResY: 120
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,DejaVu Sans,20,&H00FFFFFF,&H00FFFFFF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,1,0,7,0,0,0,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,{\\pos(0,-2)}WSS TOP
''')
def settings(**values):
 c={'RESIZE_FILTER':6,'DEINTERLACE_FILTER':11,'WSS_ENABLE':True,'WSS_ASPECT':7,'WSS_OPEN_SUBTITLES':0,**values}
 return {'controls':{str(ids[k]):v for k,v in c.items()},'test_dump_all_frames':True}
def off(item):
 item=json.loads(json.dumps(item));item['controls'][str(ids['WSS_ENABLE'])]=False;return item

def render(name,item,path=src,w=720,h=576,scan='tff',num=25,den=1):
 cfg=D/(name+'.json');cfg.write_text(json.dumps(item));prefix=D/name
 p=run([play,path,prefix,w,h,den,num,scan,16,15,0,'@'+str(cfg)]);stats=json.loads(p.stdout);data=np.frombuffer(Path(str(prefix)+'.uyvy').read_bytes(),np.uint8).reshape(-1,h,w,2).copy();assert len(data)==stats['frames']>0
 return data,Path(str(prefix)+'.s16').read_bytes(),stats

def word(item):
 c=item['controls'];v=lambda k,d=0:c.get(str(ids[k]),d)
 a=v('WSS_ASPECT');out=[8,1,2,11,4,13,14,7][a]
 for k,b in [('FILM',4),('COLOUR_PLUS',5),('HELPER',6),('TELETEXT',8),('SURROUND',11),('COPYRIGHT',12),('COPY_RESTRICTED',13)]:out|=(1<<b) if v('WSS_'+k) else 0
 out|=512 if v('WSS_OPEN_SUBTITLES')==1 else 1024 if v('WSS_OPEN_SUBTITLES')==2 else 0;return out

def decode(line):
 x=np.rint((11+(np.arange(137)+.5)*.2)*13.5-132).astype(int);bits=''.join('1' if a>94 else '0' for a in line[x,1]);assert bits[:29]=='11111000111000111000111000111';assert bits[29:53]=='000111100011110000011111'
 out=0
 for i in range(14):
  b=bits[53+6*i:59+6*i];assert b in ('000111','111000');out|=(1<<i) if b=='111000' else 0
 return out

def record(name,**extra):results.append({'name':name,'passed':True,**extra})
def compare(name,item=None,**kw):
 item=item or settings();base,pcm,_=render(name+'-off',off(item),**kw);a,sound,stats=render(name,item,**kw)
 assert np.array_equal(a[:,1:],base[:,1:]),('non-WSS rows changed',name);assert sound==pcm,('PCM changed',name)
 assert np.all(a[:,0,:,0]==128) and a[:,0,:,1].min()==16 and a[:,0,:,1].max()==172
 assert np.all(a[:,0]==a[0,0]);assert decode(a[0,0])==word(item)
 record(name,frames=len(a),word=f'{word(item):04X}',unchanged_rows=575);return a,stats
for a in range(8):compare('format-'+str(a),settings(WSS_ASPECT=a))
active=settings();active['sd_active_pixels']=704
compare('active-704',active)
for o in range(3):compare('all-flags-open-'+str(o),settings(WSS_ASPECT=3,WSS_OPEN_SUBTITLES=o,WSS_FILM=True,WSS_COLOUR_PLUS=True,WSS_HELPER=True,WSS_TELETEXT=True,WSS_SURROUND=True,WSS_COPYRIGHT=True,WSS_COPY_RESTRICTED=True))
for scan in ('tff','bff'):
 for method in range(5):compare(f'interlace-{scan}-{method}',settings(INTERLACE_FILTER=method),scan=scan)
compare('preserve-woven-off',path=woven)
compare('deinterlace-crop-resize',settings(DEINTERLACE_FILTER=0,CROP=True,CROP_LEFT='2',CROP_TOP='4',CROP_RIGHT='6',CROP_BOTTOM='8',RESIZE_FILTER=0),path=woven)
a,_=compare('euro-telecine',settings(INTERLACE_FILTER=2),path=film);assert len(a)>20
layer=settings(LOGO=True,LOGO_FILE=str(logo),LOGO_X='0',LOGO_Y='0',RESIZE_FILTER=1)
layer['subtitle1_index']=-1;layer['controls'].update({str(ids['SUB1_EXTERNAL']):True,str(ids['SUB1_FILE']):str(ass)})
compare('ass-and-logo-under-wss',layer)
for name,w,h,scan,num,den in [('pal-progressive',720,576,'p',25,1),('pal50p',720,576,'p',50,1),('ntsc480',720,480,'tff',30000,1001),('ntsc486',720,486,'bff',30000,1001),('hd',1920,1080,'tff',25,1)]:
 item=settings(WSS_ASPECT=999,WSS_OPEN_SUBTITLES=99,WSS_HELPER=True);a,pcm,_=render(name,item,w=w,h=h,scan=scan,num=num,den=den);b,ref,_=render(name+'-off',off(item),w=w,h=h,scan=scan,num=num,den=den);assert np.array_equal(a,b) and pcm==ref;record('inactive WSS on '+name)

# Before/after checkpoints, C++ alternate interlace cache, Bob and output byte equality.
for method in (0,3,4):
 item=settings(INTERLACE_FILTER=method);a,_,_=render('diag-ref-'+str(method),item);cfg=D/'diag.json';output=D/'diag-result.json';raw=D/'diag.raw';before=D/'before.bgra';after=D/'wss.bgra';final=D/'output.bgra'
 q={'file':str(src),'spec':{'width':720,'height':576,'duration':1,'timescale':25,'scan':'tff','sar_num':16,'sar_den':15},'item':item,'requests':[{'stage':'interlace','frame':2,'bgra':str(before)},{'stage':'wss','frame':2,'bgra':str(after)},{'stage':'output','frame':2,'raw':str(raw),'bgra':str(final)},{'stage':'wss','frame':4,'bob':True},{'stage':'output','frame':0,'raw':str(D/'back.raw')}]}
 cfg.write_text(json.dumps(q));run([diag,cfg,output]);r=json.loads(output.read_text());stages=[row['id'] for row in r[1]['stages']];assert stages.index('interlace')<stages.index('wss')<stages.index('output');assert after.read_bytes()==final.read_bytes() and before.read_bytes()!=after.read_bytes();assert raw.read_bytes()==a[2].tobytes() and (D/'back.raw').read_bytes()==a[0].tobytes();assert r[3]['bob'] and r[3]['field']=='Top';record('diagnostic production/checkpoint/Bob/backseek equality '+str(method))

# GUI query validation / virtual playback / diagnostic API use the same parameters.
mode={'id':1885432864,'name':'625i50 PAL','width':720,'height':576,'duration':1,'timescale':25,'scan':'interlaced-TFF'}
item=settings(WSS_ASPECT=7);item.update({'file':str(src),'device':-2,'mode':mode['id'],'mode_spec':mode,'connection':'current','aspect':'16:9'})
def request(name,q):
 p=D/(name+'-api.json');p.write_text(json.dumps(q));return json.loads(run([api,p]).stdout)
r=request('validate',{'action':'query','request':{'op':'validate','item':item}});assert r['ok'] and not r['hardware_calls'];record('GUI API validate')
r=request('virtual',{'action':'play','item':item,'stop_after_frames':3});assert r['code']==0 and r['frames']>=3 and not r['hardware_calls'] and 'WSS' in r['log'];record('virtual playback without hardware')
r=request('api-diag',{'action':'diagnostic','request':{'item':item,'stage':'wss','frame':2}});assert r['ok'] and r['meta']['stage']=='wss' and not r['hardware_calls'];record('GUI diagnostic API WSS stage')
bad=json.loads(json.dumps(item));bad['controls'][str(ids['WSS_ASPECT'])]=99;r=request('invalid',{'action':'query','request':{'op':'validate','item':bad}});assert not r['ok'] and 'WSS' in r['error'];record('invalid active WSS rejected')
bad['mode_spec']={**mode,'width':1920,'height':1080};r=request('inactive-invalid',{'action':'query','request':{'op':'validate','item':bad}});assert r['ok'];record('GUI validation ignores inactive WSS on actual HD mode')
(D/'summary.json').write_text(json.dumps({'scenarios':len(results),'results':results},indent=2)+'\n');print(f'PASS: {len(results)} WSS integration scenarios')
