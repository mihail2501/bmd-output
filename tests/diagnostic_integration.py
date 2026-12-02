"""Compare diagnostic output with production playback, including temporal filters."""
from pathlib import Path
import sys,json,subprocess,struct,zlib
D=Path(sys.argv[3]).resolve();D.mkdir(parents=True,exist_ok=True);diag=Path(sys.argv[1]).resolve();play=Path(sys.argv[2]).resolve();results=[]
def run(args):
 p=subprocess.run(list(map(str,args)),capture_output=True,timeout=45)
 if p.returncode:raise RuntimeError(p.stderr.decode(errors='replace'))
 return p.stdout
def ff(*a):return run(['ffmpeg','-v','error','-y',*a])
def fixture(name,rate='50',extra=()):
 path=D/(name+('.mkv' if extra else '.nut'));ff('-f','lavfi','-i',f'testsrc2=size=160x120:rate={rate}:duration=1.2',*extra,'-c:v','ffv1',path);return path
source=fixture('source');film=fixture('film','24000/1001');film24=fixture('film24','24');p25=fixture('p25','25');slow=fixture('slow','1')
woven=fixture('woven',extra=('-vf','interlace=scan=tff:lowpass=off','-field_order','tt'));bottom=fixture('bottom',extra=('-vf','interlace=scan=bff:lowpass=off','-field_order','bb'))
def chunk(tag,data):return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data)&0xffffffff)
logo=D/'alpha.png';logo.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',7,9,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(b''.join(b'\0'+bytes((255,255,255,128))*7 for _ in range(9))))+chunk(b'IEND',b''))
deints=['bwdif','yadif','w3fdif-simple','w3fdif-complex','estdif','ivtc','ivtc-bwdif','separatefields','field-top','field-bottom','bob','off'];resizes=['lanczos','bicubic','bilinear','spline','area','neighbor','none']
def controls(s):
 c={1232:resizes.index(s.get('resize','none')),1236:deints.index(s.get('deinterlace','off')),1238:s.get('interlace',0),1212:['auto','prog','tff','bff'].index(s.get('input_scan','auto')),1234:['letterbox','stretch','crop'].index(s.get('fit','letterbox'))}
 if any(s.get(k) for k in ('left','top','right','bottom')):c.update({1241:True,1243:str(s.get('left',0)),1246:str(s.get('top',0)),1249:str(s.get('right',0)),1252:str(s.get('bottom',0))})
 if s.get('logo'):c.update({1260:True,1262:s['logo'],1265:str(s.get('x',0)),1268:str(s.get('y',0))})
 if s.get('start') or s.get('end'):c.update({1254:True,1259:1,1256:str(s.get('start',0)),1258:str(s.get('end',0))})
 return {str(k):v for k,v in c.items()}
def trace(name,path,s,requests,item=None):
 cfg=D/(name+'-diag.json');out=D/(name+'-result.json')
 request={'file':str(path),'spec':s,'requests':requests}
 if item is not None:request['item']=item
 cfg.write_text(json.dumps(request));run([diag,cfg,out]);return json.loads(out.read_text())
def compare(name,path=source,**s):
 s={'width':160,'height':120,'timescale':25,'duration':1,**s};cfg=D/(name+'-play.json');cfg.write_text(json.dumps({'controls':controls(s),'test_dump_all_frames':True}));prefix=D/(name+'-play')
 stats=json.loads(run([play,path,prefix,s['width'],s['height'],s['duration'],s['timescale'],s.get('scan','p'),s.get('sar_num',1),s.get('sar_den',1),0,'@'+str(cfg)]));count=stats['frames'];size=s['width']*s['height']*2;data=prefix.with_suffix('.uyvy').read_bytes();assert count and len(data)==size*count
 indices=list(range(min(4,count)))+[count//2,count-2,0,count-1,count+50,max(0,count-3)];requests=[{'frame':i,'raw':str(D/f'{name}-{j}.raw')} for j,i in enumerate(indices)];traced=trace(name,path,s,requests)
 for j,(wanted,r) in enumerate(zip(indices,traced)):
  actual=min(wanted,count-1);assert r['frame']==actual,(name,wanted,r['frame']);assert (D/f'{name}-{j}.raw').read_bytes()==data[actual*size:(actual+1)*size],('raster mismatch',name,wanted)
  if wanted>=count:assert r['total_exact'] and r['total']==count,(name,r)
  assert r['cache_frames']<=24
 results.append({'name':name,'comparisons':len(requests),'frames':count,'raster_equal':True});return traced
compare('progressive')
for scan in ('tff','bff'):
 for method in range(5):compare(f'interlace-{scan}-{method}',scan=scan,interlace=method)
for name,path,num,den in [('ntsc-film',film,30000,1001),('film60',film24,30,1),('euro',film24,25,1),('25to60',p25,30,1)]:compare(name,path,scan='tff',timescale=num,duration=den)
for scan,path in [('tff',woven),('bff',bottom)]:
 compare('off-'+scan,path,scan=scan);compare('off-swap-'+scan,path,scan='bff' if scan=='tff' else 'tff',top=1,left=1);compare('off-rate-'+scan,path,scan=scan,timescale=30000,duration=1001)
for method in deints[:-1]:compare('deint-'+method,woven,deinterlace=method)
for fit in ('letterbox','stretch','crop'):compare('resize-'+fit,resize='lanczos',fit=fit,width=192,height=108,left=3,top=5,right=2,bottom=4)
for method in range(5):compare('logo-'+str(method),scan='bff',interlace=method,logo=str(logo),x=3,y=5)
for scan,method in [('p',0),('tff',2),('bff',3)]:compare('486-'+scan,width=720,height=486,scan=scan,interlace=method,logo=str(logo),x=3,y=2)
compare('trim',start=.24,end=.84,scan='tff');compare('slow-burst',slow,timescale=60)
s={'width':160,'height':120,'timescale':25,'scan':'tff','deinterlace':'bwdif','left':4,'top':2,'right':6,'bottom':4};stages=('source','deinterlace','crop','rate','resize','fit','interlace','output');r=trace('stages',woven,s,[{'stage':v,'time':.43} for v in stages])
for stage,item in zip(stages,r):
 assert item['stage']==stage and abs(item['anchor']-.43)<1e-9 and abs(item['time']-.43)<=.041
 if stage=='crop':assert (item['width'],item['height'])==(150,114)
 if stage=='deinterlace':assert item['fps_num']/item['fps_den']==50
results.append({'name':'checkpoint-geometry-time','comparisons':len(r)})
for scan in ('tff','bff'):
 requests=[{'frame':4,'bgra':str(D/(scan+'-full.bgra'))},{'frame':8,'bob':True,'bgra':str(D/(scan+'-first.bgra'))},{'frame':9,'bob':True,'bgra':str(D/(scan+'-second.bgra'))}];r=trace('bob-'+scan,source,{'width':160,'height':120,'scan':scan,'timescale':25},requests);full=(D/(scan+'-full.bgra')).read_bytes();stride=160*4
 for n,label in enumerate(('first','second')):
  parity=n if scan=='tff' else 1-n;expected=b''.join(full[((y//2)*2+parity)*stride:((y//2)*2+parity+1)*stride] for y in range(120));assert (D/(scan+'-'+label+'.bgra')).read_bytes()==expected;assert r[n+1]['field']==('Top' if parity==0 else 'Bottom') and r[n+1]['fps_num']/r[n+1]['fps_den']==50
 results.append({'name':'bob-'+scan,'comparisons':2})
r=trace('progressive-bob',source,{'width':160,'height':120,'scan':'p'},[{'bob':True,'frame':5}]);assert not r[0]['bob_available'] and not r[0]['bob'];results.append({'name':'progressive-bob-disabled','comparisons':1})
# Disabled progressive deinterlacing must not advertise a checkpoint.
for method in deints[:-1]:
 r=trace('progressive-hidden-'+method,source,{'width':160,'height':120,'deinterlace':method},[{'time':.43}])[0]
 assert not any(x['id']=='deinterlace' for x in r['stages']),method
 results.append({'name':'progressive-hidden-'+method,'comparisons':1})
r=trace('forced-prog-hidden',woven,{'width':160,'height':120,'deinterlace':'bwdif','input_scan':'prog'},[{'time':.43}])[0]
assert not any(x['id']=='deinterlace' for x in r['stages'])
results.append({'name':'forced-prog-hidden','comparisons':1})
for scan in ('tff','bff'):
 r=trace('forced-'+scan+'-visible',source,{'width':160,'height':120,'deinterlace':'bwdif','input_scan':scan},[{'stage':'deinterlace','time':.43}])[0]
 assert r['stage']=='deinterlace' and any(x['id']=='deinterlace' for x in r['stages'])
 results.append({'name':'forced-'+scan+'-visible','comparisons':1})
r=trace('hidden-stage-fallback',source,{'width':160,'height':120,'deinterlace':'bwdif'},[{'stage':'deinterlace','time':.43}])[0]
assert r['stage']=='output' and abs(r['anchor']-.43)<1e-9
results.append({'name':'hidden-stage-fallback','comparisons':1})

def seek_fixture(name, rate, filters=(), encoder=('mpeg4','-g','37','-bf','2'), extension='.mp4'):
 path=D/(name+extension)
 ff('-f','lavfi','-i',f'testsrc2=size=160x120:rate={rate}:duration=18',*filters,'-c:v',*encoder,path)
 return path

indexed=seek_fixture('seek-cfr','25')
indexed_h264=seek_fixture('seek-h264','24000/1001',encoder=('libx264','-g','59','-bf','3','-preset','fast'),extension='.mkv')
fractional=seek_fixture('seek-fractional','60000/1001',extension='.mkv')
indexed_fields=seek_fixture('seek-woven','50',('-vf','interlace=scan=tff:lowpass=off','-field_order','tt'),('ffv1','-g','31'),'.mkv')
indexed_film=seek_fixture('seek-film','24000/1001')
indexed_film24=seek_fixture('seek-film24','24')
indexed_vfr=seek_fixture('seek-vfr','25',('-vf',"select='not(eq(mod(n,5),0))'",'-fps_mode','vfr'),('ffv1','-g','31'),'.mkv')
late_gap=seek_fixture('seek-late-gap','25',('-vf',"select='not(eq(n,300))'",'-fps_mode','vfr'),extension='.mkv')

def compare_seek(name,path,settings,stage='output',bob=False,indexed_expected=True,times=(13.373,7.185,11.057),item=None):
 base={'stage':stage,'bob':bob}
 reference=[]
 for i,t in enumerate(times):
  # Short forward steps keep the original sequential graph alive, even on CFR.
  requests=[dict(base,time=k) for k in range(0,int(t),2)]
  bgra=D/f'{name}-ref-{i}.bgra'
  raster={'raw':str(bgra.with_suffix('.uyvy'))} if stage=='output' and not bob else {}
  expected=trace(f'{name}-ref-{i}',path,settings,requests+[dict(base,time=t,bgra=str(bgra),**raster)],item)[-1]
  assert not expected['indexed_seek'],(name,expected)
  reference.append((expected,bgra))
 batch=[]
 for i,(t,(expected,bgra)) in enumerate(zip(times,reference)):
  pos={'frame':expected['frame']} if i==2 else {'time':t}
  actual_bgra=D/f'{name}-seek-{i}.bgra'
  raster={'raw':str(actual_bgra.with_suffix('.uyvy'))} if stage=='output' and not bob else {}
  batch.append(dict(base,bgra=str(actual_bgra),**pos,**raster))
 traced=trace(name,path,settings,batch,item)
 for i,(actual,(expected,bgra)) in enumerate(zip(traced,reference)):
  assert actual['indexed_seek']==indexed_expected,(name,i,actual)
  for key in ('frame','field','stage','stages','effective_start'):
   assert actual[key]==expected[key],(name,i,key,actual[key],expected[key])
  assert abs(actual['time']-expected['time'])<1e-9,(name,i,actual['time'],expected['time'])
  if expected['total_exact']:assert actual['total_exact'] and actual['total']==expected['total'],(name,i,actual)
  out=Path(batch[i]['bgra'])
  assert out.read_bytes()==bgra.read_bytes(),(name,i,'BGRA')
  if 'raw' in batch[i]:assert Path(batch[i]['raw']).read_bytes()==bgra.with_suffix('.uyvy').read_bytes(),(name,i,'UYVY')
 results.append({'name':name,'comparisons':len(traced),'indexed_seek':indexed_expected,'raster_equal':True})

compare_seek('indexed-trim-crop',indexed,{'start':1.123,'end':16.05,'left':4,'top':2,'resize':'lanczos'},'crop')
compare_seek('indexed-h264-logo',indexed_h264,{'timescale':25,'logo':str(logo),'x':3,'y':5})
compare_seek('indexed-fractional',fractional,{'timescale':30,'scan':'tff'})
for method in range(5):compare_seek(f'indexed-interlace-{method}',indexed,{'scan':'bff','interlace':method})
compare_seek('indexed-bob-output',indexed,{'scan':'bff'},bob=True)
for method in ('bwdif','yadif','w3fdif-simple','w3fdif-complex','estdif','bob','separatefields','field-top','field-bottom','weave-psf'):
 compare_seek('indexed-'+method,indexed_fields,{'timescale':50,'deinterlace':method},'deinterlace')
compare_seek('indexed-preserve-fields',indexed_fields,{'scan':'bff','timescale':30000,'duration':1001})
compare_seek('sequential-ivtc',indexed_fields,{'deinterlace':'ivtc'},indexed_expected=False)
compare_seek('sequential-ivtc-bwdif',indexed_fields,{'deinterlace':'ivtc-bwdif'},indexed_expected=False)
for name,path,rate,duration in (('ntsc',indexed_film,30000,1001),('film60',indexed_film24,30,1),
                               ('euro',indexed_film24,25,1),('25to60',indexed,30,1)):
 for scan in ('tff','bff'):
  settings={'scan':scan,'timescale':rate,'duration':duration,'start':.53,'end':17.27}
  compare_seek(f'indexed-telecine-{name}-{scan}',path,settings)
  compare_seek(f'indexed-telecine-bob-{name}-{scan}',path,settings,'telecine',bob=True)
compare_seek('indexed-telecine-end',indexed_film,{'scan':'tff','timescale':30000,'duration':1001,'start':.53,'end':17.27},
             times=(16.6,16.9,15.217))
compare_seek('indexed-telecine-output-bob',indexed_h264,{'scan':'bff','timescale':30000,'duration':1001},bob=True)

sub=D/'seek-telecine.srt'
sub.write_text('1\n00:00:07,000 --> 00:00:09,000\nSECOND\n\n2\n00:00:12,000 --> 00:00:16,000\nFIRST\n',encoding='utf-8')
settings={'scan':'tff','timescale':30000,'duration':1001,'start':.53}
sub_item={'controls':{**controls(settings),'1302':True,'1304':str(sub),'1314':'DejaVu Sans'},'subtitle1_index':-1}
compare_seek('indexed-telecine-subtitles',indexed_film,settings,'telecine',item=sub_item)
compare_seek('sequential-vfr',indexed_vfr,{},'source',indexed_expected=False)
compare_seek('sequential-late-gap',late_gap,{},'source',indexed_expected=False)
compare_seek('indexed-end',indexed,{},times=(17.999,18.2,16.63))

at=13.373
stages=trace('indexed-stage-switch',indexed,{'left':2},[{'stage':stage,'time':at} for stage in ('output','crop','source','output')])
assert all(r['indexed_seek'] and r['anchor']==at for r in stages),stages
assert stages[0]['frame']==stages[-1]['frame'] and stages[0]['time']==stages[-1]['time']
results.append({'name':'indexed-stage-switch','comparisons':len(stages)})

(D/'results.json').write_text(json.dumps(results,indent=2));print(f'PASS: {len(results)} diagnostic scenarios, {sum(r["comparisons"] for r in results)} frame/metadata comparisons')
