"""Real FFmpeg decoding: still classification, longest selected stream, tails and continuous cycles."""
from pathlib import Path
import subprocess,json,sys,re,array,math,struct,zlib
from PIL import Image
check,virtual,diag=map(lambda x:Path(x).resolve(),sys.argv[1:4]);d=Path(sys.argv[4]).resolve();d.mkdir(parents=True,exist_ok=True)
ids={k:int(v) for k,v in re.findall(r'^#define\s+(IDC_\w+)\s+(\d+)',(Path(__file__).resolve().parents[1]/'src/resource.h').read_text(),re.M)}
def key(name):return str(ids['IDC_ITEM_'+name])
rows=[]
def ff(*args):subprocess.run(['ffmpeg','-v','error','-y',*map(str,args)],check=True,timeout=20)
def fixture(name,video=.4,audio=None):
 p=d/name;args=['-f','lavfi','-i',f'testsrc2=s=64x48:r=25:d={video}']
 if audio is not None:args+=['-f','lavfi','-i',f'sine=frequency=1000:sample_rate=48000:duration={audio}','-map','0:v','-map','1:a','-c:a','pcm_s16le']
 ff(*args,'-c:v','ffv1',p);return p
short=fixture('short.mkv');embedded=fixture('video04-audio2.mkv',audio=2);long=fixture('video04-audio65.mkv',audio=65);longvideo=fixture('video2-audio04.mkv',video=2,audio=.4)
audio=d/'two.wav';ff('-f','lavfi','-i','sine=frequency=800:sample_rate=48000:duration=2','-c:a','pcm_s16le',audio)
white=Image.new('RGB',(64,48),'white');png=d/'still.png';white.save(png)
images=[png]
for suffix in ['jpg','bmp','gif','webp','tiff']:
 p=d/('still.'+suffix);white.save(p);images.append(p)
rgba=Image.new('RGBA',(64,48),(255,0,0,0));rgba.paste((0,255,0,255),(20,15,40,35));rgba.save(d/'alpha.png');images.append(d/'alpha.png')
alpha16=d/'alpha16.png'
def png_chunk(kind,value):return struct.pack('>I',len(value))+kind+value+struct.pack('>I',zlib.crc32(kind+value)&0xffffffff)
alpha16.write_bytes(b'\x89PNG\r\n\x1a\n'+png_chunk(b'IHDR',struct.pack('>IIBBBBB',64,48,16,6,0,0,0))+png_chunk(b'IDAT',zlib.compress((b'\0'+struct.pack('>HHHH',65535,0,0,32768)*64)*48))+png_chunk(b'IEND',b''));images.append(alpha16)
one=d/'one.mkv';ff('-f','lavfi','-i','color=white:s=64x48:r=25','-frames:v','1','-c:v','ffv1',one);images.append(one)
mp4=d/'one.mp4';ff('-f','lavfi','-i','color=white:s=64x48:r=25','-frames:v','1','-c:v','mpeg4',mp4);images.append(mp4)
animation=d/'animated.gif';white.save(animation,save_all=True,append_images=[Image.new('RGB',(64,48),'black')],duration=80,loop=0)
def run(name,file=short,controls=None,rate=(1,25),scan='prog',**extra):
 cfg={'test_dump_all_frames':True,'controls':{key('RESIZE_FILTER'):6,key('DEINTERLACE_FILTER'):11,**(controls or {})},**extra}
 path=d/(name+'.json');path.write_text(json.dumps(cfg));prefix=d/name
 p=subprocess.run([str(check),str(file),str(prefix),'64','48',str(rate[0]),str(rate[1]),scan,'1','1','0','@'+str(path)],capture_output=True,text=True,timeout=30)
 assert p.returncode==0,(name,p.stderr)
 result=json.loads(p.stdout);pixels=Path(str(prefix)+'.uyvy').read_bytes();pcm=array.array('h');pcm.frombytes(Path(str(prefix)+'.s16').read_bytes())
 size=64*48*2;frames=[pixels[i:i+size] for i in range(0,len(pixels),size)]
 assert len(frames)==result['frames'],(name,result)
 rows.append({'name':name,**result});return result,frames,pcm
for file in images:
 probe=json.loads(subprocess.check_output([str(check),'--probe',str(file)],text=True));assert probe['still'],file
 r,p,pcm=run('image-'+file.suffix[1:]+file.stem,file,still_seconds=.2)
 assert r['frames']==5 and not any(pcm),(file,r)
 assert all(f==p[0] for f in p),file
 if file.name=='alpha16.png':assert 20<p[0][1]<75,'16-bit alpha matte not applied'
 if file.name=='alpha.png':assert all(p[0][y*128+x*2+1]==16 for y,x in [(0,0),(47,63)]),'Transparent pixels not black'
probe=json.loads(subprocess.check_output([str(check),'--probe',str(animation)],text=True));assert not probe['still']
r,_,_=run('default-ten-seconds',png);assert r['frames']==250
r,_,_=run('still-ignores-video-trim',png,{key('VIDEO_TRIM'):True,key('VIDEO_TRIM_UNIT'):1,key('VIDEO_FROM'):'7',key('VIDEO_TO'):'9'},still=True,still_seconds=.2);assert r['frames']==5
r,frames,pcm=run('embedded-hold',embedded);assert r['frames']==50 and all(f==frames[9] for f in frames[10:]) and any(pcm[-1920:])
r,frames,_=run('embedded-black',embedded,hold_last=False);assert r['frames']==50 and all(v==16 for f in frames[10:] for v in f[1::2])
# Keep long-tail video dumps small while still checking all output frame counts.
r,frames,pcm=run('long-audio-streaming',long);assert r['frames']==1625 and any(pcm[-1920:])
r,_,pcm=run('video-longer',longvideo);assert r['frames']==50 and not any(pcm[2*19200:])
r,_,_=run('unselected-audio',embedded,audio_index=-2);assert r['frames']==10
external={key('AUDIO_EXTERNAL'):True,key('AUDIO_FILE'):str(audio)}
r,gif_tail,_=run('animated-black-tail',animation,external,hold_last=False);assert r['frames']==50 and all(v==16 for f in gif_tail[4:] for v in f[1::2]),r
r,frames,_=run('external-hold',short,external);assert r['frames']==50 and all(f==frames[9] for f in frames[10:])
r,_,pcm=run('positive-delay',embedded,{key('AUDIO_DELAY'):'120'});assert r['frames']==53 and not any(pcm[:11520]) and any(pcm[11520:])
r,_,_=run('negative-delay',embedded,{key('AUDIO_DELAY'):'-120'});assert r['frames']==47
trim={key('VIDEO_TRIM'):True,key('VIDEO_TRIM_UNIT'):1,key('VIDEO_FROM'):'.08',key('VIDEO_TO'):'.24'}
r,_,_=run('shared-video-audio-trim',embedded,trim);assert r['frames']==4,r
r,_,_=run('shared-trim-delay',embedded,{**trim,key('AUDIO_DELAY'):'120'});assert r['frames']==7,r
atrim={**external,key('AUDIO_TRIM'):True,key('AUDIO_TRIM_UNIT'):1,key('AUDIO_FROM'):'.1',key('AUDIO_TO'):'.5',key('AUDIO_DELAY'):'40'}
r,_,_=run('independent-audio-trim',short,{**trim,**atrim});assert r['frames']==11,r
r,p,_=run('seek-in-embedded-tail',embedded,seek=1.2);assert r['frames']==20 and all(f==p[0] for f in p),r
r,p,_=run('seek-in-external-tail',short,{**trim,**atrim},seek=.28);assert r['frames']==6,r
r,p,_=run('still-with-long-audio',png,external,still_seconds=.2);assert r['frames']==50 and all(f==p[0] for f in p)
r,p,_=run('still-black-after-duration',png,external,still_seconds=.2,hold_last=False);assert r['frames']==50 and all(v==16 for f in p[5:] for v in f[1::2])
# Continued overlays, including subtitles whose events begin after video EOF.
srt=d/'tail.srt';srt.write_text('1\n00:00:00,800 --> 00:00:01,200\nTAIL\n')
logo=d/'logo.png';Image.new('RGB',(4,4),'red').save(logo)
controls={key('LOGO'):True,key('LOGO_FILE'):str(logo),key('LOGO_X'):'0',key('LOGO_Y'):'0',key('SUB1_EXTERNAL'):True,key('SUB1_FILE'):str(srt),key('SUB1_SIZE'):'200',key('SUB1_FONT'):'DejaVu Sans'}
r,p,_=run('tail-subtitles-logo',embedded,controls,subtitle1_index=-1,hold_last=False)
assert p[15]!=p[25] and p[25]!=p[35] and p[15]==p[35],'Subtitles froze at video EOF'
assert p[15][1]>40 and p[15][47*128+63*2+1]==16,'Logo lost / background not black'
# A held progressive deinterlace result must not restart deinterlacing raw
# moving fields (which would reintroduce combing or a two-field oscillation).
fields=d/'moving-fields.mkv';ff('-f','lavfi','-i','testsrc2=s=64x48:r=50:d=0.4,interlace=scan=tff:lowpass=off','-f','lavfi','-i','sine=sample_rate=48000:duration=2','-map','0:v','-map','1:a','-c:v','ffv1','-field_order','tt','-c:a','pcm_s16le',fields)
for method in [0,1,2,3,4,5,6,7,8,9,10,12]:
 ref,real,_=run('deint-ref-'+str(method),fields,{key('DEINTERLACE_FILTER'):method},rate=(1,50),audio_index=-2)
 value,held,_=run('deint-held-'+str(method),fields,{key('DEINTERLACE_FILTER'):method},rate=(1,50))
 assert value['frames']==100 and held[:len(real)]==real,(method,'real video EOF changed')
 assert all(frame==real[-1] for frame in held[len(real):]),(method,'held result changed after deinterlace EOF')
 value,seeked,_=run('deint-tail-seek-'+str(method),fields,{key('DEINTERLACE_FILTER'):method},rate=(1,50),seek=1.2)
 assert value['frames']==40 and all(frame==real[-1] for frame in seeked),(method,'seek into deinterlaced tail changed the held picture')
# Interlaced output follows the same duration and selected interlace algorithm.
for method in [0,1,2,3,4]:
 r,p,_=run('interlace-'+str(method),png,{key('INTERLACE_FILTER'):method},rate=(1001,30000),scan='bff',still_seconds=.2)
 assert r['frames']==6 and all(f==p[0] for f in p),r

def engine(name,q):
 path=d/(name+'.request.json');path.write_text(json.dumps(q));p=subprocess.run([str(virtual),str(path)],capture_output=True,text=True,timeout=20)
 assert p.returncode==0,(name,p.stderr);r=json.loads(p.stdout);rows.append({'name':name,**r});return r
item={'file':str(png),'device':-2,'mode':int.from_bytes(b'palp','big'),'still_seconds':.2,'controls':{key('RESIZE_FILTER'):6,key('DEINTERLACE_FILTER'):11}}
r=engine('continuous-still',{'item':item,'repeat_still':True,'stop_after_frames':35,'capture_hashes':True})
assert r['code']==0 and r['frames']==35 and len(set(r['hashes']))==1 and r['hardware_calls']==0,r
assert r['log'].count('Virtual output (Preview only)')==1 and sum(a>b for a,b in zip(r['positions'],r['positions'][1:]))>=3,'Still repetition restarted output / never restarted content time'
r=engine('repeat-disabled',{'item':item,'repeat_still':True,'disable_repeat_after_frames':15,'capture_hashes':True})
assert r['code']==0 and r['frames']==20 and len(set(r['hashes']))==1,r
for name,file,controls,expected in [('internal',embedded,{},2),('none',embedded,{},.4),('external',short,external,2),('trim',embedded,trim,.16),('still',png,{},.2)]:
 request={**item,'file':str(file),'controls':controls}
 if name=='none':request['audio_index']=-2
 r=engine('timeline-'+name,{'action':'query','request':{'op':'timeline','item':request}})
 assert r['ok'] and abs(r['data']['duration']-expected)<.00001,(name,r)
# Diagnostic can seek into an extended audio tail and an image's generated time.
mode={'width':64,'height':48,'duration':1,'timescale':25,'scan':'progressive'}
for name,file,extra,time in [('diag-still',png,{},.12),('diag-audio-tail',embedded,{'hold_last':False},1.0)]:
 request={**item,'file':str(file),'mode_spec':mode,**extra}
 r=engine(name,{'action':'diagnostic','request':{'item':request,'stage':'output','time':time}})
 assert r['ok'] and r['calls']==1 and r['meta']['anchor']>=time-.05,(name,r)
# Restarting a still's content cycle also restarts PCM and timed subtitles,
# while global output frame indices remain contiguous in PlaybackSource.
cycle_audio=d/'cycle.wav';ff('-f','lavfi','-i','sine=frequency=731:sample_rate=48000:duration=0.24','-c:a','pcm_s16le',cycle_audio)
cycle_srt=d/'cycle.srt';cycle_srt.write_text('1\n00:00:00,040 --> 00:00:00,080\nCYCLE\n')
cycle={**item,'target_frames':36,'controls':{**item['controls'],key('AUDIO_EXTERNAL'):True,key('AUDIO_FILE'):str(cycle_audio),key('SUB1_EXTERNAL'):True,key('SUB1_FILE'):str(cycle_srt),key('SUB1_SIZE'):'100',key('SUB1_FONT'):'DejaVu Sans'},'subtitle1_index':-1}
path=d/'cycle.request.json';path.write_text(json.dumps(cycle));proc=subprocess.run([sys.argv[5],str(path)],capture_output=True,text=True,timeout=30)
assert proc.returncode==0,proc.stderr
value=json.loads(proc.stdout);assert value['count']==36 and value['still'],value
for i in range(12):
 for field in ['video','audio']:
  assert value['frames'][i][field]==value['frames'][i+12][field]==value['frames'][i+24][field],(field,i,'cycle did not restart')
assert len(set(f['video'] for f in value['frames'][:12]))>1,'Subtitle never appeared'
rows.append({'name':'cycle-audio-subtitle-reset','count':36})
# An unused longer soundtrack must not extend either source type.
tracks=d/'tracks.mkv';ff('-i',short,'-i',audio,'-f','lavfi','-i','sine=sample_rate=48000:duration=5','-map','0:v','-map','1:a','-map','2:a','-c:v','copy','-c:a','pcm_s16le',tracks)
for index,length in [(1,2),(2,5),(-2,.4)]:
 r,_,_=run('selected-internal-'+str(index),tracks,audio_index=index);assert r['frames']==round(length*25),r
 r,_,_=run('selected-external-'+str(index),short,{key('AUDIO_EXTERNAL'):True,key('AUDIO_FILE'):str(tracks)},audio_index=index);assert r['frames']==round(length*25),r
# Fractional clocks must retain their global 1601/1602-sample phase even
# when a repeated content cycle has a non-multiple-of-five frame count.
frac={**cycle,'target_frames':24,'rate_num':30000,'rate_den':1001}
path=d/'fractional-cycle.json';path.write_text(json.dumps(frac));proc=subprocess.run([sys.argv[5],str(path)],capture_output=True,text=True,timeout=30)
assert proc.returncode==0,proc.stderr
value=json.loads(proc.stdout);assert value['count']==24,value
for index,frame in enumerate(value['frames']):
 assert frame['samples']==((index+1)*48000*1001//30000-index*48000*1001//30000),(index,frame)
rows.append({'name':'fractional-cycle-PCM-phase','count':24})
r=engine('fractional-virtual-cycle',{'item':{**item,'mode':int.from_bytes(b'ntsc','big')},'repeat_still':True,'stop_after_frames':19})
assert r['code']==0 and r['frames']==19,r
(d/'results.json').write_text(json.dumps(rows,indent=2)+'\n');print('PASS:',len(rows),'still/longest-track cases, including decoded frames, PCM, held/black tails, subtitles/logo, continuous repeat and diagnostic')
