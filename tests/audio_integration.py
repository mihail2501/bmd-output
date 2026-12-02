"""Exercise real MediaSource PCM and GUI engine API; no sound card required."""
from pathlib import Path
import array, json, subprocess, sys, wave

checker, virtual = [Path(x).resolve() for x in sys.argv[1:3]]
d = Path(sys.argv[3]).resolve(); d.mkdir(parents=True, exist_ok=True)
rows = []
# Bind to the public resource IDs used by the actual GUI/engine controls.
import re
resource = (Path(__file__).resolve().parents[1]/'src/resource.h').read_text()
ids = dict((k,int(v)) for k,v in re.findall(r'^#define\s+(IDC_ITEM_\w+)\s+(\d+)',resource,re.M))
EXTERNAL, FILE, TRIM, UNIT, FROM, TO, MIX, DELAY = [ids['IDC_ITEM_'+x] for x in ('AUDIO_EXTERNAL','AUDIO_FILE','AUDIO_TRIM','AUDIO_TRIM_UNIT','AUDIO_FROM','AUDIO_TO','AUDIO_MIXING','AUDIO_DELAY')]
def ff(*args):
    p=subprocess.run(['ffmpeg','-nostdin','-v','error','-y',*map(str,args)],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    if p.returncode:raise RuntimeError(p.stderr.decode(errors='replace'))
    return p.stdout
def wav(name, rate=48000, channels=2, seconds=4):
    pcm = array.array('h', ((i*37+c*1307)%20001-10000 for i in range(round(rate*seconds)) for c in range(channels)))
    path=d/name
    with wave.open(str(path),'wb') as w:
        w.setparams((channels,2,rate,0,'NONE','not compressed'));w.writeframes(pcm.tobytes())
    return path, pcm
def request(name, value):
    path=d/(name+'.json');path.write_text(json.dumps(value,ensure_ascii=False));return path
def run(name, controls=None, source=None, rate=(1000,25000), scan='p', error=None, **extra):
    controls={EXTERNAL:True,FILE:str(audio),**(controls or {})}
    cfg=request(name,{'controls':{str(k):v for k,v in controls.items()},'source_fps':25.0,**extra})
    prefix=d/name
    p=subprocess.run([str(checker),str(source or video),str(prefix),'32','32',str(rate[0]),str(rate[1]),scan,'1','1','0','@'+str(cfg)],capture_output=True,text=True,timeout=25)
    if error:
        assert p.returncode and error.lower() in p.stderr.lower(),(name,p.returncode,p.stderr)
        rows.append({'name':name,'error':error});return
    assert p.returncode==0,(name,p.stderr)
    result=json.loads(p.stdout);pcm=array.array('h');pcm.frombytes(Path(str(prefix)+'.s16').read_bytes())
    assert len(pcm)==result['audio_sample_frames']*2
    assert result['audio_sample_frames']==result['frames']*rate[0]*48000//rate[1],result
    rows.append({'name':name,**result});return result,pcm,Path(str(prefix)+'.uyvy').read_bytes()
def expected(source, count, first=0, last=None, offset=0, delay=0):
    # Source/output are already stereo PCM48 here. Integers make an independent
    # sample-by-sample reference, including trimmed/delayed leading silence.
    last=len(source)//2 if last is None else min(last,len(source)//2)
    out=array.array('h',[0])*(count*2)
    a=max(0,delay-offset);b=min(count,last-first-offset+delay)
    if b>a:
        start=first+offset+a-delay;out[a*2:b*2]=source[start*2:(start+b-a)*2]
    return out
def exact(name, controls=None, first=0, last=None, offset=0, delay=0, raw=None, **extra):
    r,pcm,pixels=run(name,controls,**extra)
    target=expected(raw if raw is not None else raw48,r['audio_sample_frames'],first,last,offset,delay)
    if pcm!=target:
        mismatch=next((i for i,(a,b) in enumerate(zip(pcm,target)) if a!=b),None)
        raise AssertionError((name,'PCM mismatch',mismatch,pcm[mismatch:mismatch+8],target[mismatch:mismatch+8]))
    video_reference=base_pixels
    if extra.get('seek',0) or (controls or {}).get(1254,False):
        options={**extra,'audio_index':-2}
        ref,_,video_reference=run(name+'_video_reference',{**(controls or {}),EXTERNAL:False},**options)
        assert r['frames']>=ref['frames'],(name,'Selected audio must not shorten video')
    assert pixels==video_reference,(name,'External audio changes video')
    return r,pcm

audio,raw48=wav("声音 audio,'[x].wav")
embedded,_=wav('embedded.wav',seconds=2)
# NUT retains a sample-accurate audio clock, making the integer PCM reference
# independent of Matroska's millisecond packet timestamp quantization on seeks.
video=d/'video.nut'
ff('-f','lavfi','-i','testsrc2=s=32x32:r=25:d=2','-i',embedded,'-map','0:v','-map','1:a','-c:v','ffv1','-c:a','pcm_s16le',video)
_,base_pcm,base_pixels=run('built_in_baseline',{EXTERNAL:False})
exact('external_stereo');exact('external_auto',audio_index=-1)
exact('external_explicit_track',audio_index=0)
exact('disabled_stale_file_trim',{EXTERNAL:False,FILE:'missing.wav',TRIM:True,FROM:'bad',TO:'bad'},raw=base_pcm)
exact('positive_delay',{DELAY:'200'},delay=9600)
exact('negative_delay',{DELAY:'-200'},delay=-9600)
exact('maximum_delay',{DELAY:'60000'},delay=2880000)
exact('maximum_advance',{DELAY:'-60000'},delay=-2880000)
exact('external_silence',audio_index=-2,raw=array.array('h'))
short,short_raw=wav('short.wav',seconds=.36)
exact('short_source_silence_tail',{FILE:str(short)},raw=short_raw)
exact('independent_audio_trim',{TRIM:True,UNIT:1,FROM:'.24',TO:'.98'},first=11520,last=47040)
exact('audio_trim_zero_to',{TRIM:True,UNIT:0,FROM:'00:00:00.240',TO:'00:00:00.000'},first=11520)
exact('audio_trim_frames',{TRIM:True,UNIT:2,FROM:'6',TO:'23'},first=11520,last=44160)
exact('audio_trim_samples',{TRIM:True,UNIT:3,FROM:'11520',TO:'47040'},first=11520,last=47040)
vtrim={1254:True,1259:1,1256:'.4',1258:'1.6'}
exact('video_trim_only',vtrim)
exact('two_independent_trims',{**vtrim,TRIM:True,UNIT:1,FROM:'.24',TO:'.98'},first=11520,last=47040)
exact('trim_positive_delay',{**vtrim,TRIM:True,UNIT:1,FROM:'.24',TO:'.98',DELAY:'120'},first=11520,last=47040,delay=5760)
exact('trim_negative_delay',{**vtrim,TRIM:True,UNIT:1,FROM:'.24',TO:'.98',DELAY:'-120'},first=11520,last=47040,delay=-5760)
exact('seek_trim_delay',{**vtrim,TRIM:True,UNIT:1,FROM:'.24',TO:'.98',DELAY:'120'},first=11520,last=47040,offset=17280,delay=5760,seek=.76)
exact('seek_during_delay',{TRIM:True,UNIT:1,FROM:'.24',DELAY:'500'},first=11520,offset=5760,delay=24000,seek=.12)
exact('seek_after_trim_end',{TRIM:True,UNIT:1,FROM:'.24',TO:'.4'},first=11520,last=19200,offset=38400,seek=.8)
exact('trim_after_audio_eof',{TRIM:True,UNIT:1,FROM:'10'},first=480000)
for name,shift,seek in [('positive',9600,0),('negative',-9600,0),('seek',9600,.76)]:
    exact('builtin_trim_delay_'+name,{EXTERNAL:False,**vtrim,DELAY:str(shift/48)},first=19200,last=76800,offset=round((seek-.4)*48000) if seek else 0,delay=shift,raw=base_pcm,seek=seek)
exact('fractional_output_clock',rate=(1001,30000))
for mix in (0,1,3,4): exact('stereo_mix_'+str(mix),{MIX:mix})
r,pcm,_=run('stereo_to_mono',{MIX:2});assert pcm[::2]==pcm[1::2] and any(pcm)
mono,_=wav('mono.wav',channels=1)
for mix in range(5):
    r,pcm,_=run('mono_mix_'+str(mix),{FILE:str(mono),MIX:mix})
    assert pcm[::2]==pcm[1::2] and any(pcm)

for sample_rate in (44100,96000):
    path,_=wav('rate_'+str(sample_rate)+'.wav',rate=sample_rate)
    for trimmed in (False,True):
        controls={FILE:str(path)};start=.12 if trimmed else 0;end=.66 if trimmed else 0
        if trimmed:controls.update({TRIM:True,UNIT:3,FROM:str(round(start*sample_rate)),TO:str(round(end*sample_rate))})
        r,pcm,_=run('resample_'+str(sample_rate)+'_'+str(trimmed),controls)
        chain=f'atrim=start_sample={round(start*sample_rate)}'+(f':end_sample={round(end*sample_rate)}' if end else '')+',asetpts=PTS-STARTPTS,aresample=48000,aformat=sample_fmts=s16:channel_layouts=stereo'
        ref=array.array('h');ref.frombytes(ff('-i',path,'-af',chain,'-f','s16le','pipe:1'))
        ref=ref[:len(pcm)];ref.extend([0]*(len(pcm)-len(ref)));assert pcm==ref,('resample',sample_rate,trimmed)

# Containers may have video and several audio streams; selecting #2 must not
# accidentally select the video's #1 or silently fall back to Auto.
container=d/'multiple.mkv'
ff('-f','lavfi','-i','color=s=16x16:r=5:d=4','-i',audio,'-i',mono,'-map','0:v','-map','1:a','-map','2:a','-c:v','ffv1','-c:a','pcm_s16le','-metadata:s:a:0','language=eng','-metadata:s:a:1','title=Mono test',container)
exact('container_select_stereo',{FILE:str(container)},audio_index=1)
r,pcm,_=run('container_select_mono',{FILE:str(container)},audio_index=2);assert pcm[::2]==pcm[1::2] and any(pcm)
probe=json.loads(subprocess.check_output([str(checker),'--probe',str(container)],text=True));assert probe['streams'][2]['title']=='Mono test'
rows.append({'name':'container_probe_tracks','audio_streams':2})
for codec,suffix in [('flac','flac'),('aac','m4a'),('libmp3lame','mp3')]:
    file=d/('compressed.'+suffix);ff('-i',audio,'-c:a',codec,file)
    r,pcm,_=run('codec_'+suffix,{FILE:str(file)})
    ref=array.array('h');ref.frombytes(ff('-i',file,'-af','aresample=48000:async=1:first_pts=0:out_chlayout=stereo,aformat=sample_fmts=s16','-f','s16le','pipe:1'))
    ref=ref[:len(pcm)];ref.extend([0]*(len(pcm)-len(ref)))
    assert pcm==ref,suffix
surround=d/'surround.wav'
ff('-f','lavfi','-i','aevalsrc=0.1*sin(2*PI*311*t)|0.08*sin(2*PI*503*t)|0.07*sin(2*PI*701*t)|0.05*sin(2*PI*83*t)|0.06*sin(2*PI*907*t)|0.04*sin(2*PI*1103*t):s=48000:d=2:c=5.1','-c:a','pcm_s16le',surround)
for mix in range(5):
    r,pcm,_=run('surround_mix_'+str(mix),{FILE:str(surround),MIX:mix})
    chain={0:'',1:'pan=stereo|FL=FL|FR=FR,',2:'aresample=out_chlayout=mono,pan=stereo|c0=c0|c1=c0,',3:'',4:''}[mix]+'aresample=48000:async=1:first_pts=0:out_chlayout=stereo'+({3:':matrix_encoding=dolby',4:':matrix_encoding=dplii'}.get(mix,''))+',aformat=sample_fmts=s16'
    assert pcm.tobytes()==ff('-i',surround,'-af',chain,'-f','s16le','pipe:1')[:len(pcm)*2],mix
noaudio=d/'noaudio.mkv';ff('-i',video,'-map','0:v','-c','copy',noaudio)
exact('video_has_no_audio',source=noaudio)
long,long_raw=wav('long.wav',seconds=70)
r,_=exact('long_audio_extends_video',{FILE:str(long)},raw=long_raw)
assert r['frames']==1750, r
shifted_audio=d/'audio_origin_5.nut';ff('-i',audio,'-c:a','copy','-output_ts_offset','5',shifted_audio)
exact('external_nonzero_origin',{FILE:str(shifted_audio)})
shifted_video=d/'video_origin_3.nut';ff('-i',video,'-c','copy','-output_ts_offset','3',shifted_video)
exact('independent_origins',{FILE:str(shifted_audio)},source=shifted_video)
offset_container=d/'audio_offset.nut'
ff('-f','lavfi','-i','color=s=16x16:r=5:d=4','-itsoffset','0.2','-i',audio,'-map','0:v','-map','1:a','-c:v','ffv1','-c:a','pcm_s16le',offset_container)
exact('external_stream_offset',{FILE:str(offset_container)},delay=9600,audio_index=1)
exact('external_trim_before_stream',{FILE:str(offset_container),TRIM:True,UNIT:1,FROM:'.1'},delay=4800,audio_index=1)
exact('external_trim_after_stream',{FILE:str(offset_container),TRIM:True,UNIT:1,FROM:'.3'},first=4800,audio_index=1)
import struct,zlib
def chunk(kind,value):return struct.pack('>I',len(value))+kind+value+struct.pack('>I',zlib.crc32(kind+value)&0xffffffff)
logo=d/'logo.png';logo.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',3,3,8,6,0,0,0))+chunk(b'IDAT',zlib.compress((b'\0'+b'\xff'*12)*3))+chunk(b'IEND',b''))
r,pcm,pixels=run('external_with_logo',{ids['IDC_ITEM_LOGO']:True,ids['IDC_ITEM_LOGO_FILE']:str(logo),ids['IDC_ITEM_LOGO_X']:'3',ids['IDC_ITEM_LOGO_Y']:'5'})
assert pcm==raw48[:len(pcm)] and all(pixels[y*64+x*2+1]==235 for y in range(5,8) for x in range(3,6))
r,pcm,_=run('external_with_telecine',rate=(1000,30000),scan='tff')
assert r['telecine']=='23232' and pcm==raw48[:len(pcm)]
corrupt=d/'corrupt.wav';corrupt.write_bytes(b'not audio')
errors=[('empty_file',{FILE:''},'Choose an external'),('missing_file',{FILE:'missing.wav'},'unavailable'),
 ('corrupt_file',{FILE:str(corrupt)},'external audio'),('no_audio',{FILE:str(noaudio)},'no decodable audio'),
 ('wrong_stream',{FILE:str(container)},'no longer exists',{'audio_index':0}),
 ('missing_stream',{},'no longer exists',{'audio_index':20}),
 ('negative_trim',{TRIM:True,UNIT:1,FROM:'-1'},'Negative trim'),
 ('reversed_trim',{TRIM:True,UNIT:1,FROM:'1',TO:'.5'},'To must be after'),
 ('fractional_sample',{TRIM:True,UNIT:3,FROM:'1.5'},'whole source samples'),
 ('sample_timecode',{TRIM:True,UNIT:3,FROM:'00:00:01.000'},'whole source samples'),
 ('bad_unit',{TRIM:True,UNIT:9},'Invalid audio Trim units'),
 ('unknown_fps',{TRIM:True,UNIT:2,FROM:'3'},'known source video',{'source_fps':0})]
for name,controls,error,*extra in errors: run(name,controls,error=error,**(extra[0] if extra else {}))

# Validate/play through the production GUI engine, with the physical boundary
# stubbed unavailable. Also check actionable row context and bounded cancel.
def engine(name,payload):
    p=subprocess.run([str(virtual),str(request(name,payload))],capture_output=True,text=True,timeout=15)
    assert p.returncode==0,(name,p.stderr);value=json.loads(p.stdout);rows.append({'name':name,**value});return value
def item(path=audio,**extra):return {'file':str(video),'device':-2,'mode':int.from_bytes(b'hp50','big'),'playlist_row':7,'controls':{str(EXTERNAL):True,str(FILE):str(path)},**extra}
for name,path,okay in [('valid',audio,True),('missing',d/'missing.wav',False),('invalid',noaudio,False)]:
    r=engine('validate_'+name,{'action':'query','request':{'op':'validate','item':item(path)}});assert r['ok']==okay
r=engine('virtual_external',{'item':item(),'stop_after_frames':6});assert r['code']==0 and r['frames']==6 and r['hardware_calls']==0 and 'External audio:' in r['log']
r=engine('cancel_external',{'item':item(),'cancel_ms':80});assert r['code']==0 and r['elapsed']<3 and r['hardware_calls']==0
r=engine('row_error',{'item':item(d/'missing.wav')});assert r['code']!=0 and 'Playlist row 7' in r['log'] and 'External audio file' in r['log']
(d/'results.json').write_text(json.dumps(rows,indent=2,ensure_ascii=False)+'\n')
print('PASS:',len(rows),'external audio / Mixing / PCM / GUI API cases')
