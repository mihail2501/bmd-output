"""Seek/Trim regression: MPEG-PS AC-3/MP2, real playback API and optional user sample.
Generated media is temporary; no third-party sample is stored in the release.
"""
from pathlib import Path
import sys,json,subprocess,hashlib,math,array
checker=Path(sys.argv[1]).resolve();virtual=Path(sys.argv[2]).resolve();d=Path(sys.argv[3]).resolve();d.mkdir(parents=True,exist_ok=True)
rows=[]
def run(args,timeout=45):
 p=subprocess.run(list(map(str,args)),capture_output=True,text=True,timeout=timeout)
 assert p.returncode==0,(args[0],p.stderr)
 return p

def play(name,source,start=0,seek=False,audio=True,external=None,dump=False,seconds=1,end=0):
 name=name.replace('.','p')
 cfg={'test_dump_all_frames':dump,'controls':{'1232':6,'1236':11,'1238':0}}
 if seek:cfg['seek']=start
 else:cfg['controls'].update({'1254':True,'1259':1,'1256':str(start),'1258':str(end)})
 if not audio:cfg['audio_index']=-2
 if external:cfg['controls'].update({'1281':True,'1283':str(external),'1293':True,'1298':1,'1295':'3.2'})
 path=d/(name+'.json');path.write_text(json.dumps(cfg));prefix=d/name
 p=run([checker,source,prefix,720,486,1001,30000,'bff',1,1,seconds,'@'+str(path)])
 stat=json.loads(p.stdout);assert stat['frames']>0,(name,stat)
 assert stat['audio_sample_frames']==stat['frames']*48000*1001//30000,(name,stat)
 assert p.stderr.count('Skipping incomplete first audio packet after seek')<=1,(name,p.stderr)
 return stat,prefix,p.stderr,cfg

def baseline(name,source):
 stat,prefix,log,_=play(name+'-baseline',source,dump=True,seconds=0)
 size=720*486*2;hashes=[]
 with prefix.with_suffix('.uyvy').open('rb') as f:
  while data:=f.read(size):
   assert len(data)==size;hashes.append(hashlib.sha256(data).hexdigest())
 assert len(hashes)==stat['frames'];prefix.with_suffix('.uyvy').unlink()
 pcm=array.array('h');pcm.frombytes(prefix.with_suffix('.s16').read_bytes())
 return hashes,pcm

def check_source(name,source,starts):
 hashes,pcm=baseline(name,source)
 for method in ('trim','seek'):
  for start in starts:
   tag=f'{name}-{method}-{start:g}'
   stat,prefix,log,_=play(tag,source,start,method=='seek')
   digest=hashlib.sha256(prefix.with_suffix('.uyvy').read_bytes()).hexdigest()
   # MPEG timestamps can round the exact boundary to either adjacent frame.
   at=math.ceil(start*30000/1001-1e-8)
   candidates=range(max(0,at-1),min(len(hashes),at+2))
   assert any(hashes[i]==digest for i in candidates),(tag,'seek missed requested video frame',at,[i for i,x in enumerate(hashes) if x==digest][:10])
   assert stat['nonzero_samples']>0,(tag,'lost audio')
   # Compare a later audio window to sequential decoding. Ignore the small
   # boundary/concealment window; detect lost timing or a silent replacement.
   actual=array.array('h');actual.frombytes(prefix.with_suffix('.s16').read_bytes())
   expected=round(stat['effective_start']*48000);offset=6000
   assert len(actual)>2*(offset+1024)
   def loss(delta):
    a=expected+offset+delta
    if a<0 or 2*(a+1024)>=len(pcm):return float('inf')
    return sum((actual[2*(offset+j)]-pcm[2*(a+j)])**2 for j in range(0,1024,16))
   rough=min(range(-2400,2401,16),key=loss);shift=min(range(rough-16,rough+17),key=loss)
   # AC-3/MP2 headers around PES boundaries can differ by one audio frame.
   assert abs(shift)<=1536,(tag,'audio alignment >32ms',shift)
   rows.append({'name':tag,'frames':stat['frames'],'first_video_matches':True,'audio_alignment_samples':shift,'seek_fragment_skipped':bool(log.count('Skipping incomplete first audio packet after seek'))})
   prefix.with_suffix('.s16').unlink();prefix.with_suffix('.uyvy').unlink()

ac3=d/'generated-ac3.mpg';mp2=d/'generated-mp2.mpg'
run(['ffmpeg','-v','error','-y','-f','lavfi','-i','testsrc2=size=160x120:rate=30000/1001:duration=6.2','-f','lavfi','-i','aevalsrc=0.4*sin(2*PI*(311*t+43*t*t)):s=48000:d=6.2','-c:v','mpeg2video','-flags','+ildct+ilme','-top','0','-g','15','-bf','2','-q:v','3','-c:a','ac3','-b:a','192k','-ac','2','-f','vob',ac3])
run(['ffmpeg','-v','error','-y','-i',ac3,'-c:v','copy','-c:a','mp2','-b:a','192k','-f','mpeg',mp2])
for name,source in [('ac3',ac3),('mp2',mp2)]:check_source(name,source,[0,.01,.2,1,1.1,2.137,3.25,4.5])
# The external input has its own timestamp seek and the same boundary rule.
for external in (ac3,mp2):
 for start in (.2,2.137):
  name=f'external-{external.stem}-{start:g}'
  stat,prefix,log,_=play(name,ac3,start,external=external)
  assert stat['frames']==30 and stat['nonzero_samples']>0,(name,stat)
  rows.append({'name':name,'frames':stat['frames'],'external_audio':True,'seek_fragment_skipped':bool(log.count('Skipping incomplete first audio packet after seek'))})
# Verify the same engine entry point called by the GUI, without a card.
for source in (ac3,mp2):
 for method in ('trim','seek'):
  _,_,_,cfg=play('api-prepare-'+source.stem+'-'+method,source,2.137,method=='seek')
  item={'file':str(source),'device':-2,'mode':int.from_bytes(b'ntsc','big'),**cfg}
  request=d/('api-'+source.stem+'-'+method+'.json');request.write_text(json.dumps({'item':item,'stop_after_frames':4}))
  p=run([virtual,request],timeout=15);r=json.loads(p.stdout)
  assert r['code']==0 and r['frames']==4 and r['hardware_calls']==0,(source,method,r)
  rows.append({'name':request.stem,'frames':r['frames'],'hardware_calls':0})
# A later damaged frame must still fail; recovery is not a blanket decoder
# error suppression. Replace one known AC-3 header well inside generated data.
data=bytearray(ac3.read_bytes());headers=[];at=0
while True:
 at=data.find(b'\x0b\x77',at)
 if at<0:break
 if at+7<len(data) and data[at+4]==0x14 and data[at+5]>>3==8:headers.append(at)
 at+=2
assert len(headers)>100
at=headers[len(headers)*2//3];data[at:at+7]=b'\0'*7
bad=d/'midstream-damaged.mpg';bad.write_bytes(data)
for start in (0,1.1):
 cfg={'seek':start,'controls':{'1232':6,'1236':11}};path=d/('damaged-'+str(start).replace('.','p')+'.json');path.write_text(json.dumps(cfg))
 p=subprocess.run(list(map(str,[checker,bad,d/'damaged-check',720,486,1001,30000,'bff',1,1,0,'@'+str(path)])),capture_output=True,text=True,timeout=45)
 assert p.returncode!=0 and 'Feed audio decoder:' in p.stderr,(start,p.stderr)
 rows.append({'name':'later-corruption-'+str(start),'decoder_error_preserved':True})
# Matroska with video Cues, and audio that lasts a second past the picture.
mkv=d/'indexed-tail.mkv'
run(['ffmpeg','-v','error','-y','-f','lavfi','-i','testsrc2=size=96x64:rate=50:duration=4',
     '-f','lavfi','-i','sine=frequency=800:sample_rate=48000:duration=5',
     '-c:v','libx264','-g','50','-c:a','pcm_s16le',mkv])
def virtual_request(name,q):
 request=d/(name+'.json');request.write_text(json.dumps(q))
 return json.loads(run([virtual,request],timeout=20).stdout)

item={'file':str(mkv),'device':-2,'mode':int.from_bytes(b'palp','big'),
      'controls':{'1232':6,'1236':11}}
late=virtual_request('late-mkv',{'item':{**item,'seek':3.0,'debug':True},'stop_after_frames':3})
assert late['code']==0 and late['frames']==3 and abs(late['positions'][0]-3.02)<.002,late
assert 'Embedded audio seek: video stream 0' in late['log'],late['log']
rows.append({'name':'late-mkv','audio_seek':'video index'})

trim={'1254':True,'1259':1,'1256':'0.8','1258':'2.4'}
for name,extra,end in [('progressive',{'audio_index':-2},4.0),
                       ('interlaced',{'mode':int.from_bytes(b'pal ','big'),'audio_index':-2},4.0),
                       ('audio-tail',{},5.0),
                       ('trimmed',{'controls':{**item['controls'],**trim}},2.4)]:
 base_item={**item,**extra}
 end_result=virtual_request('right-edge-'+name,{'item':{**base_item,'seek':end,'seek_to_end':True},'capture_hashes':True})
 assert end_result['code']==0 and end_result['frames']==1 and abs(end_result['last_time']-end)<.045,(name,end_result)
 if name in ('progressive','trimmed'):
  sequential=virtual_request('sequential-'+name,{'item':base_item,'capture_hashes':True})
  assert end_result['hashes'][0]==sequential['hashes'][-1],(name,'wrong final picture')
 rows.append({'name':'right-edge-'+name,'last_position':end_result['last_time'],'frames':1})

cancelled=virtual_request('cancel-trim',{'action':'query','cancel_after_checks':16,
   'request':{'op':'trim_point','file':str(mkv),'time':3.6}})
assert not cancelled['ok'] and 'exit requested' in cancelled['error'].lower(),cancelled
rows.append({'name':'cancel-trim','interrupted':True})

if len(sys.argv)>4:check_source('user-sample',Path(sys.argv[4]).resolve(),[0,.01,.2,1,1.1,3,5,10,15])
(d/'summary.json').write_text(json.dumps(rows,indent=2));print('PASS:',len(rows),'audio/video Trim and seek scenarios')
