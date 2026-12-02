"""Visible Trim -> save/load -> real frame selection; no hidden time metadata."""
from pathlib import Path
import json,subprocess,sys,math,array
edit=Path(sys.argv[1]).resolve();media=Path(sys.argv[2]).resolve();virtual=Path(sys.argv[3]).resolve();d=Path(sys.argv[4]).resolve();d.mkdir(parents=True,exist_ok=True)
rows=[]
def run(args,timeout=60):
 p=subprocess.run(list(map(str,args)),capture_output=True,text=True,timeout=timeout)
 assert p.returncode==0,(args[0],p.stderr)
 return p.stdout

def ff(*args):return run(['ffmpeg','-nostdin','-v','error','-y',*args])
def corrected(file,value,unit=1,end=False):return json.loads(run([edit,file,value,unit,int(end)]))
def query(name,request):
 path=d/(name+'.json');path.write_text(json.dumps({'action':'query','request':request}));r=json.loads(run([virtual,path]));assert r['ok'],r;return r['data']
def point(file,time,end=False):return query('point',{'op':'trim_point','file':str(file),'time':time,'end':end})
def play(name,file,from_,to='0',external=None):
 c={'1232':6,'1236':11,'1254':True,'1259':1,'1256':str(from_),'1258':str(to)}
 if external:c.update({'1281':True,'1283':str(external),'1293':True,'1298':1,'1295':str(from_),'1297':str(to)})
 cfg=d/(name+'.json');cfg.write_text(json.dumps({'test_dump_all_frames':True,'controls':c}))
 out=d/name;r=json.loads(run([media,file,out,64,48,1,25,'tff',1,1,1,'@'+str(cfg)]))
 return r,Path(str(out)+'.uyvy').read_bytes(),Path(str(out)+'.s16').read_bytes()

long=d/'25p.nut'
ff('-f','lavfi','-i',"nullsrc=size=64x48:rate=25:duration=134,geq=lum='16+mod(N,200)':cb=128:cr=128",'-f','lavfi','-i','aevalsrc=0.3*sin(2*PI*(311*t+43*t*t)):s=48000:d=134','-c:v','ffv1','-c:a','pcm_s16le','-ac',2,long)
for unit,value,wanted in [(1,'132.5','132.52'),(0,'00:02:12.500','00:02:12.520')]:
 r=corrected(long,value,unit);assert r['text']==wanted and abs(r['time']-132.52)<1e-10,r
 for repeat in range(3):
  r2=corrected(long,r['text'],unit);assert r2['text']==wanted and r2['time']==r['time'],r2
 rows.append({'name':'focus-correction-'+str(unit),'text':wanted,'same_after_repeated_blur':True})
# API queried by the actual GUI shares the decoded boundary with the formatter.
p=point(long,132.5);assert p['resolved'] and abs(p['time']-132.52)<1e-10
r=corrected(long,'133.5',1,True);assert r['text']=='133.52',r
rows.append({'name':'to-excluded-frame','text':r['text']})
for unit in (0,1,2):
 r=corrected(long,'0',unit,True);assert r['queries']==0 and r['text']==('00:00:00.000' if unit==0 else '0'),r
rows.append({'name':'zero-EOF-unchanged'})
assert corrected(long,'3313',2)['text']=='3313'
# Store only the displayed value. The loaded playlist still selects the frame.
value=corrected(long,'132.5')['text'];saved=d/'saved.bmdplaylist';saved.write_text(json.dumps({'controls':{'1256':value}}));loaded=json.loads(saved.read_text())['controls']['1256']
a,va,aa=play('loaded',long,loaded);b,vb,ab=play('explicit',long,'132.52')
assert a['effective_start']==b['effective_start']==132.52 and va==vb and aa==ab
rows.append({'name':'save-load-visible-value','text':loaded,'raster_PCM_equal':True})
# Manually copying the displayed value to an independent external audio trim
# gives matching source times; it does not retain the old 132.5 audio start.
external=d/'same-audio.wav';ff('-i',long,'-vn','-c:a','copy',external)
r,v,p=play('external-same-visible',long,loaded,external=external);assert p==aa and v==va
rows.append({'name':'external-audio-manual-copy','same_PCM':True})
for rate in ('24000/1001','30000/1001','60000/1001'):
 num,den=map(int,rate.split('/'));fps=num/den;file=d/(str(num)+'.nut')
 ff('-f','lavfi','-i',f"nullsrc=size=64x48:rate={rate}:duration=3,geq=lum='16+mod(N,200)':cb=128:cr=128",'-c:v','ffv1',file)
 for n in (1,2,10,23):
  request=(n-.5)/fps
  r=corrected(file,format(request,'.12f'));actual=r['time'];text=r['text']
  assert 0<=actual-float(text)<.001000001 and abs(actual-n/fps)<1e-9,(rate,n,r)
  for repeat in range(4):
   again=corrected(file,text);assert again['text']==text and abs(again['time']-actual)<1e-10,(rate,n,again)
  a,va,_=play('decimal-'+str(num)+'-'+str(n),file,text);b,vb,_=play('exact-'+str(num)+'-'+str(n),file,format(actual,'.17g'))
  assert a['effective_start']==b['effective_start'] and va==vb
  tc=corrected(file,format(request,'.12f'),0);assert abs(tc['time']-actual)<1e-10
  rows.append({'name':'fractional-'+str(num)+'-'+str(n),'shown':text,'actual':actual,'repeat_and_save_stable':True})
 # To past video EOF is shown as the end of the final decoded frame.
 r=corrected(file,'99',1,True);assert 2.9<float(r['text'])<3.1 and r['resolved'],r
 rows.append({'name':'to-EOF-'+str(num),'shown':r['text']})
# VFR selects an actual timestamp rather than a frame-grid calculation.
vfr=d/'vfr.nut'
ff('-f','lavfi','-i','testsrc2=size=64x48:rate=25:duration=0.4','-vf',"settb=1/1000,setpts='if(eq(N,0),0,if(eq(N,1),40,if(eq(N,2),110,160+(N-3)*50)))'",'-fps_mode','vfr','-enc_time_base','1/1000','-c:v','ffv1',vfr)
r=corrected(vfr,'.05');assert r['text']=='0.11' and abs(r['time']-.11)<1e-10,r
rows.append({'name':'VFR-visible-real-PTS','text':r['text']})
# Closely spaced frames use extra digits only when 1ms would select a neighbour.
fast=d/'3000fps.nut';ff('-f','lavfi','-i','testsrc2=size=64x48:rate=3000:duration=0.01','-c:v','ffv1',fast)
r=corrected(fast,'.0001');assert 0<float(r['text'])<.001,r
again=corrected(fast,r['text']);assert again['text']==r['text'] and again['time']==r['time']
rows.append({'name':'sub-ms-distinguishes-frames','text':r['text']})
# The requested Details line is gone; the 24 supported modes remain.
devices=query('devices',{'op':'devices'});v=next(x for x in devices if x.get('virtual'));assert 'format_catalogue' not in v
modes=query('modes',{'op':'modes','device':-2});assert len(modes)==24
rows.append({'name':'virtual-details-only','mode_count':len(modes)})
(d/'summary.json').write_text(json.dumps(rows,indent=2));print('PASS:',len(rows),'visible Trim / field roundtrip / external audio / Details scenarios')
