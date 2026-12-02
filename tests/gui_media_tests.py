from pathlib import Path
import array,json,subprocess,sys
checker=Path(sys.argv[1]).resolve();d=Path(sys.argv[2]).resolve();rows=[]
def check(name,controls,source='surround.mkv',**extra):
 cfg=d/(name+'.json');cfg.write_text(json.dumps({'controls':{str(k):v for k,v in controls.items()},**extra}))
 out=d/name
 p=subprocess.run([str(checker),str(d/source),str(out),'720','576','1000','25000','tff','16','15','0','@'+str(cfg)],capture_output=True,text=True,timeout=30)
 if p.returncode:raise RuntimeError(name+': '+p.stderr)
 r=json.loads(p.stdout);pcm=array.array('h',Path(str(out)+'.s16').read_bytes());rows.append({'name':name,**r});return r,pcm
r,pcm=check('trim_seek',{1254:True,1256:'0.5',1258:'1.5',1259:1},'wide_тест 1920x817.mkv',seek=0.75)
assert r['frames'] in (18,19),r
for unit in (0,1,2):
 r,_=check('zero_trim_'+str(unit),{1254:True,1256:'00:00:00.000' if unit==0 else '0',1258:'00:00:00.000' if unit==0 else '0',1259:unit},'wide_тест 1920x817.mkv',source_fps=25)
 assert r['frames']==50,'Zero To must mean end of source, not an empty segment'
r,pcm=check('mono',{1292:2});assert any(pcm) and pcm[0::2]==pcm[1::2]
for mix in (0,1,3,4):
 r,pcm=check('mix_'+str(mix),{1292:mix});assert r['frames']==25 and any(pcm)
r,pcm=check('silence',{},audio_index=-2);assert not any(pcm)
r,pcm=check('positive_delay',{1289:'200'});assert not any(pcm[:int(.19*48000)*2]) and any(pcm[int(.25*48000)*2:])
r,pcm=check('delay_after_seek',{1289:'200'},'wide_тест 1920x817.mkv',seek=.5);assert any(pcm[:4800*2]),'Seek incorrectly restarted the audio delay'
r,pcm=check('negative_delay',{1289:'-200'});assert any(pcm[:4800*2]),'Advanced audio missing'
for fit in (0,1,2):
 r,_=check('fit_'+str(fit),{1234:fit},'wide_тест 1920x817.mkv');assert r['frames']==50
r,_=check('manual_crop',{1241:True,1243:'10',1246:'8',1249:'10',1252:'8'},'wide_тест 1920x817.mkv');assert r['frames']==50
(d/'gui-results.json').write_text(json.dumps(rows,indent=2));print('PASS:',len(rows),'GUI media cases')
