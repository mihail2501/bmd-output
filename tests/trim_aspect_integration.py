"""Actual decoded Trim anchors, field pairing, audio/subtitle origin, square SAR."""
from pathlib import Path
import sys,json,subprocess,math,hashlib,struct
exe=Path(sys.argv[1]).resolve();diag=Path(sys.argv[2]).resolve();virtual=Path(sys.argv[3]).resolve();d=Path(sys.argv[4]).resolve();d.mkdir(parents=True,exist_ok=True)
results=[]
def run(args,timeout=90):
 p=subprocess.run(list(map(str,args)),capture_output=True,text=True,timeout=timeout)
 assert p.returncode==0,(args[0],p.stderr)
 return p

def ff(*args):return run(['ffmpeg','-nostdin','-v','error','-y',*args])
def item(start=0,**extra):
 c={'1232':6,'1236':11,'1238':0,'1254':True,'1259':1,'1256':str(start)}
 return {'controls':c,**extra}
def play(name,source,q,scan='tff',rate=25,den=1,w=64,h=48,seconds=1):
 path=d/(name+'.json');q={'test_dump_all_frames':True,**q};path.write_text(json.dumps(q));out=d/name
 r=json.loads(run([exe,source,out,w,h,den,rate,scan,1,1,seconds,'@'+str(path)]).stdout)
 video=Path(str(out)+'.uyvy').read_bytes();audio=Path(str(out)+'.s16').read_bytes();assert len(video)==r['frames']*w*h*2
 return r,video,audio

def trace(name,source,q,stage='output',w=64,h=48,scan='tff',time=0):
 path=d/(name+'-diag.json');out=d/(name+'-meta.json');raw=d/(name+'-diag.raw')
 path.write_text(json.dumps({'file':str(source),'spec':{'width':w,'height':h,'scan':scan,'timescale':25},'item':q,'requests':[{'stage':stage,'time':time,'raw':str(raw)}]}))
 run([diag,path,out]);return json.loads(out.read_text())[0],raw.read_bytes()

def same(name,source,a,b,**spec):
 ra,va,aa=play(name+'-fractional',source,a,**spec);rb,vb,ab=play(name+'-exact',source,b,**spec)
 assert ra['frames']==rb['frames'] and va==vb and aa==ab,(name,ra,rb,'raster/PCM differs')
 assert abs(ra['effective_start']-rb['effective_start'])<1e-10
 results.append({'name':name,'frames':ra['frames'],'effective_start':ra['effective_start'],'identical_raster_pcm':True});return ra,va,aa

long=d/'frame-grid25.nut'
ff('-f','lavfi','-i',"nullsrc=size=64x48:rate=25:duration=134,geq=lum='16+mod(N,200)':cb=128:cr=128",'-f','lavfi','-i','aevalsrc=0.3*sin(2*PI*(311*t+43*t*t)):s=48000:d=134','-c:v','ffv1','-c:a','pcm_s16le','-ac','2',long)
# The user's literal example. Fields must be two halves of the same frame.
for scan in ('tff','bff'):
 for method in range(5):
  a=item(132.5);b=item(132.52)
  a['controls']['1238']=b['controls']['1238']=method
  ra,video,audio=same('long25-'+scan+'-'+str(method),long,a,b,scan=scan)
  assert abs(ra['effective_start']-132.52)<1e-10
  for offset in range(0,len(video),64*48*2):
   frame=video[offset:offset+64*48*2]
   assert frame[1]==frame[64*2+1],('mixed source fields',scan,method)
# All Units feed the same selected timestamp.
a=item(0);a['controls'].update({'1259':2,'1256':'3313'});a['source_fps']=25
same('frames3313',long,a,item(132.52))
a=item(0);a['controls'].update({'1259':0,'1256':'00:02:12.500'})
same('timecode132p5',long,a,item(132.52))
# Audio Delay and a later seek share the resolved Video Trim origin.
for delay in (-200,200):
 a=item(132.5);b=item(132.52);a['controls']['1289']=b['controls']['1289']=str(delay)
 same('audio-delay-'+str(delay),long,a,b)
a=item(132.5,seek=132.581);b=item(132.52,seek=132.60)
same('later-seek',long,a,b)
# Independent external Audio Trim is relative to the resolved Video Trim From.
external=d/'external.wav';ff('-f','lavfi','-i','aevalsrc=0.3*sin(2*PI*(311*t+43*t*t)):s=48000:d=4','-c:a','pcm_s16le','-ac','2',external)
for seek in (0,132.581):
 a=item(132.5,seek=seek);b=item(132.52,seek=132.60 if seek else 0)
 for q in (a,b):q['controls'].update({'1281':True,'1283':str(external),'1293':True,'1298':1,'1295':'1'})
 same('external-'+str(seek).replace('.','p'),long,a,b)
# The diagnostic graph starts at exactly the same source frame as playback.
a=item(132.5);r,video,_=play('diagnostic-ref',long,a)
meta,raw=trace('diagnostic-trim',long,a)
assert abs(meta['effective_start']-132.52)<1e-10 and raw==video[:64*48*2]
results.append({'name':'diagnostic-same-raster','effective_start':meta['effective_start']})
# Subtitle timestamps remain on the original source timeline.
srt=d/'late.srt';srt.write_text('1\n00:02:12,520 --> 00:02:13,200\nTrim timing\n',encoding='utf-8')
a=item(132.5);b=item(132.52)
for q in (a,b):q['controls'].update({'1302':True,'1304':str(srt),'1314':'DejaVu Sans','1316':'200'});q['subtitle1_index']=-1
_,subtitle_video,_=same('subtitle-origin',long,a,b,w=160,h=120)
assert max(subtitle_video[1::2])>210,'subtitle layer was not rendered'
# Long GOPs and sparse MPEG-PS indexes must retain the same selected frame.
gop=d/'long-gop.mpg'
ff('-f','lavfi','-i',"nullsrc=size=64x48:rate=25:duration=12,geq=lum='16+mod(N,200)':cb=128:cr=128",'-c:v','mpeg2video','-g','250','-bf','2','-sc_threshold','0','-q:v','2','-an','-f','mpeg',gop)
_,baseline,_=play('long-gop-baseline',gop,item(),seconds=0)
r,video,_=same('long-gop-seek',gop,item(2.137),item(2.16))
size=64*48*2;assert video[:size]==baseline[54*size:55*size]
# Rational timestamp boundaries; microsecond rounding must not drop a frame.
ntsc=d/'frame-grid2997.nut'
ff('-f','lavfi','-i',"nullsrc=size=64x48:rate=30000/1001:duration=134,geq=lum='16+mod(N,200)':cb=128:cr=128",'-c:v','ffv1',ntsc)
actual=math.ceil(132.5*30000/1001)*1001/30000
same('rational2997',ntsc,item(132.5),item(actual),rate=30000,den=1001)
# Irregular source PTS: nominal FPS would choose 0.08, actual frame is 0.11.
vfr=d/'irregular.nut'
ff('-f','lavfi','-i','testsrc2=size=64x48:rate=25:duration=0.4','-vf',"settb=1/1000,setpts='if(eq(N,0),0,if(eq(N,1),40,if(eq(N,2),110,160+(N-3)*50)))'",'-fps_mode','vfr','-enc_time_base','1/1000','-c:v','ffv1',vfr)
r,_,_=same('vfr-actual-pts',vfr,item(.05),item(.11),scan='p')
assert abs(r['effective_start']-.11)<1e-8,r
# Without audio, a tiny interval containing no video frame remains empty.
q=item(.01);q['controls']['1258']='.02';q['audio_index']=-2;r,_,_=play('empty-trim',long,q,seconds=0)
assert r['frames']==0,r
results.append({'name':'empty-trim','frames':0})
# The selected 10 ms of audio now extends that empty video interval to one
# complete output frame, with its remaining PCM interval zero-padded.
q.pop('audio_index');r,_,_=play('audio-only-trim-interval',long,q,seconds=0)
assert r['frames']==1 and r['nonzero_samples']>0,r
results.append({'name':'audio-only-trim-interval','frames':1})
# Square pixels must exactly equal an identically encoded square-SAR source.
square=d/'square.nut';anam=d/'anamorphic.nut'
for source,sar in ((square,'1'),(anam,'16/15')):
 ff('-f','lavfi','-i','testsrc2=size=160x120:rate=25:duration=1.2','-vf','setsar='+sar,'-c:v','ffv1',source)
for fit in (0,1,2):
 q=item();q['controls'].update({'1232':0,'1234':fit,'1216':1})
 ref=item();ref['controls'].update({'1232':0,'1234':fit})
 a,video,_=play('square-override-'+str(fit),anam,q,scan='p',w=200,h=120)
 b,reference,_=play('square-reference-'+str(fit),square,ref,scan='p',w=200,h=120)
 assert video==reference and 'setsar=1' in a['filter'] and 'setdar=iw/ih' not in a['filter']
 meta,_=trace('square-input-'+str(fit),anam,q,stage='input',w=200,h=120,scan='p')
 row=next(r for r in meta['stages'] if r['id']=='input');assert row['sar_num']==row['sar_den'],row
 results.append({'name':'square-fit-'+str(fit),'sar':[row['sar_num'],row['sar_den']],'identical_reference':True})
# Auto still retains the file SAR; Custom DAR remains a separate working path.
q=item();q['controls'].update({'1232':0,'1234':0})
_,auto_video,_=play('file-aspect',anam,q,scan='p',w=200,h=120)
q['controls']['1216']=1
_,square_video,_=play('forced-square',anam,q,scan='p',w=200,h=120)
assert auto_video!=square_video,'Square override has no geometric effect'
q['controls'].update({'1216':2,'1218':'4','1221':'3'})
_,custom_video,_=play('custom-aspect',anam,q,scan='p',w=200,h=120)
assert custom_video==square_video
results.append({'name':'auto-custom-preserved','ok':True})
# Resize None continues ignoring aspect overrides by design.
q=item();q['controls']['1216']=1
same('none-ignores-aspect',anam,q,item(),scan='p',w=200,h=120)
# Production GUI entry points with the same saved controls.
for action in ('play','diagnostic'):
 q=item(.5);q['controls'].update({'1232':0,'1216':1})
 m={'width':200,'height':120,'duration':1,'timescale':25,'scan':'progressive'}
 base={'file':str(anam),'device':-2,'mode':int.from_bytes(b'palp','big'),'mode_spec':m,**q}
 path=d/('gui-'+action+'.json')
 request={'item':base,'stop_after_frames':3} if action=='play' else {'action':'diagnostic','request':{'item':base,'stage':'input','time':0}}
 path.write_text(json.dumps(request));r=json.loads(run([virtual,path],timeout=15).stdout)
 if action=='play':assert r['code']==0 and r['frames']==3 and r['hardware_calls']==0 and abs(r['last_time']-.58)<1e-8,r
 else:assert r['ok'] and r['calls']==1 and abs(r['meta']['effective_start']-.52)<1e-10,r
 results.append({'name':'gui-'+action,'ok':True})
# A new diagnostic request/Close can cancel the extra timestamp probe.
q=item(132.5);base={'file':str(long),'mode_spec':{'width':64,'height':48,'duration':1,'timescale':25,'scan':'progressive'},**q}
path=d/'cancel-alignment.json';path.write_text(json.dumps({'action':'diagnostic','cancel_after_checks':5,'request':{'item':base,'stage':'output','time':0}}))
r=json.loads(run([virtual,path],timeout=10).stdout)
assert r.get('cancelled') and r['calls']==0,r
results.append({'name':'cancel-trim-alignment','cancelled':True})
(d/'summary.json').write_text(json.dumps(results,indent=2));print('PASS:',len(results),'actual Trim / field pairing / audio / subtitles / square SAR scenarios')
