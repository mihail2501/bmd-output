"""Real packet extraction: cache reuse, preemption, cancellation, rendering and cleanup."""
from pathlib import Path
import json,subprocess,sys,time,selectors,shutil,os,re
check=Path(sys.argv[1]).resolve();d=Path(sys.argv[2]).resolve();d.mkdir(parents=True,exist_ok=True)
ids={k:int(v) for k,v in re.findall(r'^#define\s+(IDC_\w+)\s+(\d+)',(Path(__file__).resolve().parents[1]/'src/resource.h').read_text(),re.M)}
def key(n):return str(ids['IDC_ITEM_'+n])
def ff(*args):subprocess.run(['ffmpeg','-v','error','-y',*map(str,args)],check=True,timeout=30)
srt=d/'sample.srt';srt.write_text('1\n00:00:00,000 --> 00:00:01,000\nFIRST\n\n2\n01:00:00,000 --> 01:00:02,000\nLAST\n')
ass=d/'sample.ass';ass.write_text('''[Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 480
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,DejaVu Sans,48,&H00FFFFFF,&H00FFFFFF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,20,20,20,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,ASS
''')
font=Path('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf');assert font.exists()
a=d/'long-a.mkv';ff('-f','lavfi','-i','color=gray:s=64x48:r=25:d=160','-i',srt,'-i',srt,'-i',ass,'-map','0:v','-map','1:s','-map','2:s','-map','3:s','-c:v','ffv1','-c:s','copy','-attach',font,'-metadata:s:t','mimetype=application/x-truetype-font',a)
b=d/'long-b.mkv';c=d/'long-c.mkv';shutil.copy2(a,b);shutil.copy2(a,c)
err=(d/'checker.stderr').open('w');p=subprocess.Popen([str(check)],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=err,text=True,bufsize=1);selector=selectors.DefaultSelector();selector.register(p.stdout,selectors.EVENT_READ)
rows=[]
def ask(q,ok=True,timeout=15):
 p.stdin.write(json.dumps(q)+'\n');p.stdin.flush();assert selector.select(timeout),('checker timeout',q,p.poll());line=p.stdout.readline();assert line,('checker exited',p.poll(),(d/'checker.stderr').read_text());r=json.loads(line);assert r['ok']==ok,(q,r);return r.get('data',r)
def cache(action,**kw):return ask({'action':'cache','request':{'action':action,**kw}})
def states(*files,tracks=None):return cache('status',files=[{'file':str(f),'tracks':tracks or [],'key':i} for i,f in enumerate(files)],drain_logs=False)['files']
def until(fn,timeout=10):
 end=time.monotonic()+timeout
 while time.monotonic()<end:
  value=fn()
  if value:return value
  time.sleep(.005)
 raise AssertionError('condition timed out')
def request(f,tracks=[1],**kw):return cache('request',file=str(f),tracks=tracks,**kw)
def ready(f,tracks=[1]):return until(lambda: states(f,tracks=tracks)[0]['state']=='ready')
def record(name,**data):rows.append({'name':name,**data})
def item(file=a,embedded=True):return {'file':str(file),'device':-2,'mode':int.from_bytes(b'palp','big'),'audio_index':-2,'subtitle1_index':1 if embedded else -2,'controls':{key('RESIZE_FILTER'):6,key('DEINTERLACE_FILTER'):11,key('SUB1_FONT'):'DejaVu Sans',key('SUB1_SIZE'):'100'}}
try:
 root=d/'cache';cache('configure',directory=str(root),all=True,test_step_delay_ms=6)
 # Shared cache and all supported tracks in one traversal.
 request(a);request(a);ready(a)
 st=states(a)[0];assert st['passes']==1 and st['tracks']==[1,2,3],st
 report=cache('status',files=[]);directory=Path(report['directory']);assert directory.is_dir()
 assert len(list(directory.rglob('*.packets')))==3 and len(list(directory.rglob('font-*.bin')))==1
 assert not list(directory.rglob('*.partial'));record('all tracks, shared duplicate, disk fonts',passes=st['passes'])
 cache('retain',files=[]);assert states(a,tracks=[1])[0]['state']=='ready';request(a);ready(a);assert states(a)[0]['passes']==1;record('complete cache survives unused settings / Cancel')
 # Later selection, style and repeat playback use packets already prepared.
 ask({'action':'play','item':item()});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3 and r['stages']==[],r
 request(a,[2]);ready(a,[2]);assert states(a)[0]['passes']==1;record('ready playback and track switch do not rescan')
 # A video with subtitles OFF starts while another extraction is still active.
 request(b);until(lambda:states(b)[0]['packets']>=64)
 ask({'action':'play','item':item(embedded=False)});r=ask({'action':'join'});assert r['code']==0 and not r['stages'],r
 assert states(b)[0]['state']!='ready','Fixture completed before nonblocking check';record('subtitles off does not wait')
 # An urgent file preempts B, preserving B's pass and read cursor.
 request(c,urgent=True);until(lambda:states(b,c)[0]['state']=='paused')
 snap=states(b)[0];assert snap['passes']==1 and snap['packets']>0,snap
 ready(c);ready(b);assert states(b)[0]['passes']==1,states(b)
 log=cache('status',files=[])['log'];assert any('paused:' in line and str(b) in line for line in log) and any('resumed:' in line and str(b) in line for line in log),log
 record('urgent preempts and resumes without restarting',passes=1)
 # Selected-only mode: initial subset, then a new pass only for missing tracks.
 ask({'action':'shutdown'});assert not directory.exists();cache('configure',directory=str(root),all=False,test_step_delay_ms=3)
 request(a);ready(a);assert states(a)[0]['tracks']==[1]
 request(a,[1,2]);ready(a,[1,2]);st=states(a)[0];assert st['passes']==2 and st['tracks']==[1,2],st;record('selected-only mode and later missing track',passes=2)
 # Removing all users cancels partial extraction, but leaves complete cache reusable.
 request(b);until(lambda:states(b)[0]['packets']>=64);cache('retain',files=[str(a)]);until(lambda:states(b)[0]['state']=='cancelled')
 directory=Path(cache('status',files=[])['directory']);assert not list(directory.rglob('*.partial'))
 assert states(a,tracks=[1])[0]['state']=='ready';request(b);ready(b);assert states(b)[0]['passes']==2;record('cancel incomplete, retain complete, explicit retry')
 # Playback waits in the preparation phase; Stop cancels that wait without an error.
 ask({'action':'shutdown'});cache('configure',directory=str(root),all=True,test_step_delay_ms=10)
 ask({'action':'play','item':item(c)});until(lambda:ask({'action':'play_status'})['waiting'])
 r=ask({'action':'play_status'});assert r['frames']==0 and r['stages']==[1],r
 ask({'action':'stop'});r=ask({'action':'join'});assert r['code']==0 and r['frames']==0 and r['stages']==[1,0],r
 cache('retain',files=[]);until(lambda:states(c)[0]['state']=='cancelled');record('Stop cancels preparation wait, no decoder failure')
 # Normal waiting transitions to video, and the same pass serves future requests.
 ask({'action':'play','item':item(c)});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3 and r['stages']==[1,0],r
 assert states(c)[0]['passes']==2;record('wait finishes before first output frame')
 # Modification invalidates the source identity even if its name is unchanged.
 old=states(c)[0];stat=c.stat();os.utime(c,ns=(stat.st_atime_ns,stat.st_mtime_ns+1000000000));request(c);ready(c);st=states(c)[0];assert st['passes']==1,st;record('changed source invalidates cache')
 # Snapshot demands match external/None/internal and duplicate layers.
 x=item();assert ask({'action':'ui_tracks','item':x})==[1]
 x['controls'][key('SUB1_EXTERNAL')]=True;assert ask({'action':'ui_tracks','item':x})==[]
 x['subtitle2_index']=2;assert ask({'action':'ui_tracks','item':x})==[2]
 x['controls'][key('SUB1_EXTERNAL')]=False;x['subtitle2_index']=1;assert ask({'action':'ui_tracks','item':x})==[1];record('UI demand excludes external/None and shares duplicate layers')
 # A new source identity must cancel an obsolete waiter, not leave it queued forever.
 ask({'action':'shutdown'});cache('configure',directory=str(root),all=True,test_step_delay_ms=10)
 ask({'action':'play','item':item(c)});until(lambda:ask({'action':'play_status'})['waiting'])
 stat=c.stat();os.utime(c,ns=(stat.st_atime_ns,stat.st_mtime_ns+1000000000));request(c)
 until(lambda:ask({'action':'play_status'})['done']);r=ask({'action':'join'});assert r['code']!=0,r
 ask({'action':'play','item':item(c)});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3,r
 record('source replaced during wait cancels obsolete request and permits retry')
 # Invalid cache storage must not stop video with no selected subtitles.
 directory=Path(cache('status',files=[])['directory']);ask({'action':'shutdown'});assert not directory.exists()
 bad=d/'not-a-directory';bad.write_text('file');cache('configure',directory=str(bad/'cache'),all=True)
 r=ask({'action':'cache','request':{'action':'request','file':str(a),'tracks':[1]}},ok=False);assert 'error' in r
 ask({'action':'play','item':item(embedded=False)});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3,r
 ask({'action':'play','item':item()});r=ask({'action':'join'});assert r['code']!=0 and any('ERROR:' in line for line in r['log']),r;record('cache error isolated from video without subtitles')
 ask({'action':'shutdown'});record('normal shutdown deletes session and incomplete jobs')
 # External text classification uses the real demuxer, including Unicode BOM.
 cache('configure',directory=str(root),all=False,test_step_delay_ms=8)
 text_as_mkv=d/'text-renamed.mkv';shutil.copy2(srt,text_as_mkv)
 unicode_text=d/'unicode-renamed.bin';unicode_text.write_bytes(srt.read_text().encode('utf-16'))
 utf32=d/'utf32.bin';utf32.write_bytes(srt.read_text().encode('utf-32'))
 ssa=d/'text.ssa';shutil.copy2(ass,ssa)
 for f in [srt,ass,text_as_mkv,unicode_text,utf32,ssa]:
  request(f,[0]);st=states(f,tracks=[0])[0];assert st['state']=='direct' and st['job_state']=='direct',st
 alias=d/'text-link.srt';alias.unlink(missing_ok=True);alias.symlink_to(srt)
 request(alias,[0]);assert states(alias,tracks=[0])[0]['state']=='direct'
 assert cache('status',files=[])['directory']==''
 assert not cache('status',files=[])['log'];record('actual SRT/ASS/SSA/BOM text stays direct even with container suffix')
 # Containers remain containers even without video or with a misleading suffix.
 container_as_srt=d/'container-renamed.srt';shutil.copy2(a,container_as_srt)
 mks=d/'subtitles-only.mks';ff('-i',srt,'-map','0:s','-c','copy','-f','matroska',mks)
 for f,track in [(container_as_srt,1),(mks,0)]:
  request(f,[track]);ready(f,[track]);assert states(f)[0]['passes']==1
 record('container classification ignores extension and video presence')
 def external(video,sub,track=1):
  x=item(video,embedded=False);x['subtitle1_index']=track;x['controls'].update({key('SUB1_EXTERNAL'):True,key('SUB1_FILE'):str(sub)});return x
 # UI requests carry source-specific tracks, not the main video's filename.
 x=external(a,b);x['subtitle2_index']=2;x['controls'].update({key('SUB2_EXTERNAL'):True,key('SUB2_FILE'):str(b)})
 assert ask({'action':'ui_sources','item':x})=={str(b):[1,2]}
 for path,tracks in ask({'action':'ui_sources','item':x}).items():request(Path(path),tracks)
 ready(b,[1,2]);assert states(b)[0]['passes']==1 and states(b)[0]['tracks']==[1,2]
 log=cache('status',files=[])['log'];assert any('extracting:' in line and str(b) in line for line in log) and any('ready:' in line and str(b) in line for line in log)
 ask({'action':'play','item':x});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3 and not r['stages'],r
 assert states(b)[0]['passes']==1;record('external source queued before Play, two layers share one selected-only pass and logs')
 # Two cold external sources produce one preparation phase, then video.
 ask({'action':'shutdown'});cache('configure',directory=str(root),all=False,test_step_delay_ms=10)
 x=external(a,b);x['subtitle2_index']=2;x['controls'].update({key('SUB2_EXTERNAL'):True,key('SUB2_FILE'):str(c)})
 assert ask({'action':'ui_sources','item':x})=={str(b):[1],str(c):[2]}
 ask({'action':'play','item':x});until(lambda:ask({'action':'play_status'})['waiting']);r=ask({'action':'join'})
 assert r['code']==0 and r['frames']==3 and r['stages']==[1,0],r
 assert states(b)[0]['tracks']==[1] and states(c)[0]['tracks']==[2]
 assert ask({'action':'ui_merge','states':['ready','extracting']})=='extracting'
 assert ask({'action':'ui_merge','states':['queued','direct','ready']})=='queued'
 assert ask({'action':'ui_merge','states':['failed','extracting']})=='failed'
 assert ask({'action':'ui_merge','states':['ready','direct']})==''
 record('two external containers wait as one phase, UI combines both required states')
 # A main container and a different external source use both original indices.
 x=item(a);x['subtitle2_index']=2;x['controls'].update({key('SUB2_EXTERNAL'):True,key('SUB2_FILE'):str(c)})
 assert ask({'action':'ui_sources','item':x})=={str(a):[1],str(c):[2]}
 ask({'action':'play','item':x});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3,r
 record('main and external container layers share common preparation path')
 # Plain external subtitles and OFF never depend on another container's scan.
 ask({'action':'shutdown'});cache('configure',directory=str(root),all=True,test_step_delay_ms=50)
 request(b);until(lambda:states(b)[0]['packets']>=64)
 ask({'action':'play','item':external(a,srt,0)});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3 and not r['stages'],r
 assert states(b)[0]['state']!='ready';record('plain external text starts while unrelated container extracts')
 # Retain/Cancel/Stop identify the external source, never its hosting row.
 cache('retain',files=[str(b)]);assert states(b)[0]['state']!='cancelled'
 ask({'action':'play','item':external(a,b)});until(lambda:ask({'action':'play_status'})['waiting'])
 ask({'action':'stop'});r=ask({'action':'join'});assert r['code']==0 and r['frames']==0 and r['stages']==[1,0],r
 cache('retain',files=[]);until(lambda:states(b)[0]['state']=='cancelled')
 record('external container retained by source, Stop and unused draft cancellation')
 # Same external source used by another row reuses the prepared packet cache.
 cache('configure',directory=str(root),all=True,test_step_delay_ms=0);request(b);ready(b);passes=states(b)[0]['passes']
 ask({'action':'play','item':external(c,b)});r=ask({'action':'join'});assert r['code']==0 and r['frames']==3 and not r['stages'],r
 assert states(b)[0]['passes']==passes;record('external source cache shared across different video rows')
 directory=Path(cache('status',files=[])['directory']);ask({'action':'shutdown'});assert not directory.exists()

 p.stdin.close();assert p.wait(timeout=10)==0
 (d/'results.json').write_text(json.dumps(rows,indent=2)+'\n');print('PASS:',len(rows),'background cache scenarios')
finally:
 if p.poll() is None:p.kill();p.wait()
 err.close()
