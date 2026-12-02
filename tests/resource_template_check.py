"""Inspect actual Win32 dialog templates and manifest in the linked release EXE.
Static inspection only: does not execute Windows controls or simulate GUI QA.
"""
import struct,sys,json,re
from pathlib import Path
binary=Path(sys.argv[1]);data=binary.read_bytes()
def u16(p):return struct.unpack_from('<H',data,p)[0]
def u32(p):return struct.unpack_from('<I',data,p)[0]
pe=u32(0x3c);assert data[pe:pe+4]==b'PE\0\0' and u16(pe+4)==0x8664
opt=pe+24;assert u16(opt)==0x20b
sections=[]
for i in range(u16(pe+6)):
 off=opt+u16(pe+20)+40*i
 vs,va,rawsize,raw=struct.unpack_from('<IIII',data,off+8);sections.append((va,max(vs,rawsize),raw))
def fileoff(rva):
 for va,size,raw in sections:
  if va<=rva<va+size:return raw+rva-va
 raise AssertionError(('RVA outside sections',rva))
root=fileoff(u32(opt+128));resources={}
def walk(at,path=()):
 count=u16(root+at+12)+u16(root+at+14)
 for i in range(count):
  ident,child=struct.unpack_from('<II',data,root+at+16+8*i)
  key=ident if not ident&0x80000000 else 'string'
  if child&0x80000000:walk(child&0x7fffffff,path+(key,))
  else:
   rva,size=struct.unpack_from('<II',data,root+child);o=fileoff(rva);resources[path+(key,)]=data[o:o+size]
walk(0)
assert all(path[2]==0x0409 for path in resources), 'Expected English (default) resources'
def parse(blob):
 pos=0
 def word():
  nonlocal pos
  n=struct.unpack_from('<H',blob,pos)[0];pos+=2;return n
 def field():
  nonlocal pos
  v=word()
  if v==0xffff:return word()
  if v==0:return ''
  chars=[v]
  while (v:=word()):chars.append(v)
  return ''.join(map(chr,chars))
 version,signature,helpid,dialog_exstyle,style,count,x,y,w,h=struct.unpack_from('<HHIIIHhhhh',blob,0);assert version==1 and signature==0xffff;pos=26
 rect=[0,0,w,h]
 menu,cls,title=field(),field(),field()
 if style&0x40:
  point,weight,italic,charset=struct.unpack_from('<HHBB',blob,pos);pos+=6;font=field()
 items=[]
 for _ in range(count):
  pos=(pos+3)&~3
  helpid,ex,style,x,y,w,h,ident=struct.unpack_from('<IIIhhhhI',blob,pos);pos+=24
  cls,title=field(),field();extra=word();pos+=extra
  items.append({'id':ident,'rect':[x,y,w,h],'class':cls,'title':title,'style':style,'exstyle':ex})
 ids=[c['id'] for c in items if c['id']!=0xffffffff];assert len(ids)==len(set(ids)),('duplicate ID',ids)
 return {'rect':rect,'exstyle':dialog_exstyle,'items':items}
header=Path(__file__).parents[1]/'src/resource.h'
ids={k:int(v) for k,v in re.findall(r'^#define\s+(\w+)\s+(\d+)\s*$',header.read_text(),re.M)}
dialogs={str(path[1]):parse(blob) for path,blob in resources.items() if path[0]==5}
profile_select=dialogs[str(ids['IDD_PROFILE_SELECT'])]
profile_new=dialogs[str(ids['IDD_PROFILE_NEW'])]
assert profile_select['rect']==[0,0,244,118]
assert profile_new['rect']==[0,0,244,57]
select_items={c['id']:c for c in profile_select['items']}
new_items={c['id']:c for c in profile_new['items']}
assert {key:c['rect'] for key,c in select_items.items()}=={
 0xffffffff:[7,7,230,8],ids['IDC_PROFILE_LIST']:[7,18,230,76],ids['IDC_PROFILE_CREATE']:[7,97,55,14],
 ids['IDC_PROFILE_REMOVE']:[96,97,45,14],1:[144,97,45,14],2:[192,97,45,14]}
assert {key:c['rect'] for key,c in new_items.items()}=={
 0xffffffff:[7,7,230,8],ids['IDC_PROFILE_NAME']:[7,18,230,13],
 ids['IDC_PROFILE_CREATE_SWITCH']:[71,37,70,14],1:[144,37,45,14],2:[192,37,45,14]}
assert select_items[ids['IDC_PROFILE_LIST']]['style']&1  # LBS_NOTIFY
assert select_items[ids['IDC_PROFILE_REMOVE']]['title']=='&Remove'
assert new_items[ids['IDC_PROFILE_CREATE_SWITCH']]['title']=='Create and &Switch'
assert dialogs[str(ids['IDD_LOG'])]['exstyle']&1  # WS_EX_DLGMODALFRAME
icon_groups={key[1]:blob for key,blob in resources.items() if key[0]==14}
icon_images={key[1]:blob for key,blob in resources.items() if key[0]==3}
assert min(icon_groups)==ids['IDI_BMD_OUTPUT']
for name,filename in [('IDI_BMD_OUTPUT','bmd_output.ico'),('IDI_BMD_PREVIEW','bmd_preview.ico'),
                      ('IDI_BMD_DIAGNOSTIC','bmd_diagnostic.ico')]:
 ico=header.with_name(filename).read_bytes()
 group=icon_groups[ids[name]]
 assert ico[:6]==group[:6], name
 for i in range(struct.unpack_from('<H',ico,4)[0]):
  ico_entry=6+16*i
  group_entry=6+14*i
  size,offset=struct.unpack_from('<II',ico,ico_entry+8)
  image_id=struct.unpack_from('<H',group,group_entry+12)[0]
  assert icon_images[image_id]==ico[offset:offset+size], (name,i)
diag=dialogs[str(ids['IDD_DIAGNOSTIC'])];assert diag['rect']==[0,0,490,508]
def control(dialog,name):return next(c for c in dialog['items'] if c['id']==ids[name])
editor=dialogs[str(ids['IDD_PLAYLIST_ITEM'])];video=dialogs[str(ids['IDD_VIDEO_ITEM'])]
assert editor['rect']==[0,0,314,324]
status=control(editor,'IDC_ITEM_OUTPUT_INFO')
assert status['class'].lower()=='msctls_statusbar32' and status['rect']==[0,312,314,12]
assert status['style']&3==3 and not status['style']&0x100 # CCS_BOTTOM, no SBARS_SIZEGRIP
assert not any(c['id']==ids['IDC_ITEM_OUTPUT_INFO'] for c in video['items'])
assert control(video,'IDC_ITEM_OUTPUT_APPLY_ALL')['rect']==[153,192,55,14]
assert control(video,'IDC_ITEM_OUTPUT_APPLY_ALL')['title']=='Apply to all'
assert control(video,'IDC_ITEM_OUTPUT_ONLY_UNSET')['rect']==[211,193,73,12]
assert control(video,'IDC_ITEM_OUTPUT_ONLY_UNSET')['style']&15==3
assert all(c['id']!=2 for c in diag['items'])
assert control(diag,'IDC_DIAG_IMAGE')['exstyle']&0x20000
assert not control(diag,'IDC_DIAG_IMAGE')['style']&0x300000
assert control(diag,'IDC_DIAG_FRAME')['rect']==[175,476,44,13]
assert control(diag,'IDC_DIAG_FRAME_SPIN')['rect']==[209,476,10,13]
status=control(diag,'IDC_DIAG_STATUS');assert status['class'].lower()=='msctls_statusbar32' and status['rect']==[0,496,490,12]
wss=dialogs[str(ids['IDD_WSS_ITEM'])]
assert control(wss,'IDC_ITEM_WSS_MODE_GROUP')['style']&15==7
for name in ('IDC_ITEM_WSS_CAMERA','IDC_ITEM_WSS_FILM'):assert control(wss,name)['style']&15==9
assert control(wss,'IDC_ITEM_WSS_CAMERA')['style']&0x20000
assert control(wss,'IDC_ITEM_WSS_HELPER_GROUP')['style']&0x20000
assert control(wss,'IDC_ITEM_WSS_OTHERS_GROUP')['id']==1519
manifests=[blob.decode('utf-8') for path,blob in resources.items() if path[0]==24]
settings=dialogs[str(ids['IDD_SETTINGS'])]
assert settings['rect']==[0,0,150,218]
for name,title,rect in [('IDC_SETTINGS_FFMPEG_GROUP','FFmpeg libraries',[5,5,140,48]),
                        ('IDC_SETTINGS_GENERAL_GROUP','General',[5,55,140,87])]:
 group=control(settings,name)
 assert group['title']==title and group['rect']==rect and group['style']&15==7
assert control(settings,'IDC_SETTINGS_FFMPEG')['rect']==[41,17,80,13]
assert control(settings,'IDC_SETTINGS_BROWSE')['rect']==[125,17,15,14]
assert control(settings,'IDC_SETTINGS_BROWSE')['title']=='…'
assert control(settings,'IDC_SETTINGS_INFO')['rect']==[15,33,122,16]
assert not any(c['title']=='Check' for c in settings['items'])
assert any(c['title']=='Logging detail level:' for c in settings['items'])
assert control(settings,'IDC_SETTINGS_LOGLEVEL')['rect']==[102,123,38,300]
skip=control(settings,'IDC_SETTINGS_SKIP_UNPLAYABLE')
assert skip['rect']==[13,67,118,10] and skip['style']&15==3
assert skip['title']=='Skip unplayable items'
seconds=control(settings,'IDC_SETTINGS_STILL_SECONDS')
assert seconds['rect']==[102,81,38,13] and seconds['exstyle']&0x200
spin=control(settings,'IDC_SETTINGS_STILL_SECONDS_SPIN')
assert spin['class'].lower()=='msctls_updown32' and spin['rect']==[130,81,10,13]
assert spin['style']&0xb4==0xb4 and not spin['style']&2  # Fractional buddy is updated by the dialog.
assert settings['items'].index(spin)==settings['items'].index(seconds)+1
assert control(settings,'IDC_SETTINGS_HOLD_LAST')['rect']==[13,97,120,10]
assert control(settings,'IDC_SETTINGS_HOLD_LAST')['style']&15==3
assert control(settings,'IDC_SETTINGS_SUB_ALL')['rect']==[13,109,131,10]
assert control(settings,'IDC_SETTINGS_BUTTON_STYLE_GROUP')['title']=='Button style'
for name,title in [('IDC_SETTINGS_BUTTON_OUTLINE','Outline'),('IDC_SETTINGS_BUTTON_SOLID','Solid')]:
 c=control(settings,name);assert c['title']==title and c['style']&15==9
assert control(settings,'IDC_SETTINGS_BUTTON_OUTLINE')['style']&0x20000
assert control(settings,'IDC_SETTINGS_SD_ACTIVE_GROUP')['title']=='SD active pixels per video line'
for name,title in [('IDC_SETTINGS_SD_ACTIVE_720','720 (ITU-601)'),('IDC_SETTINGS_SD_ACTIVE_704','704 (PC)')]:
 c=control(settings,name);assert c['title']==title and c['style']&15==9
assert control(settings,'IDC_SETTINGS_SD_ACTIVE_720')['style']&0x20000
precise=control(video,'IDC_ITEM_CROP_PRECISE')
assert precise['title']=='Precise' and precise['rect']==[8,132,41,10] and precise['style']&15==3
main=dialogs[str(ids['IDD_MAIN'])]
assert control(main,'IDC_MAIN_SEEK')['rect']==[44,131,187,16]
master=control(main,'IDC_MAIN_VOLUME')
assert master['class'].lower()=='msctls_trackbar32' and master['rect']==[233,131,42,16]
for name in ('IDC_MAIN_TIME_ELAPSED','IDC_MAIN_TIME_TOTAL'):
 assert control(main,name)['style']&0x100
audio=dialogs[str(ids['IDD_AUDIO_SUB_ITEM'])]
assert control(audio,'IDC_ITEM_AUDIO_INFO')['rect']==[10,45,132,8]
for name,rect in [('IDC_ITEM_AUDIO_REPLAYGAIN',[145,45,46,10]),('IDC_ITEM_AUDIO_MIXING_LABEL',[10,59,21,8]),('IDC_ITEM_AUDIO_MIXING',[35,57,80,300]),('IDC_ITEM_AUDIO_VOLUME_LABEL',[125,59,38,8]),('IDC_ITEM_AUDIO_VOLUME',[165,57,29,13]),('IDC_ITEM_AUDIO_VOLUME_SPIN',[184,57,10,13])]:
 assert control(audio,name)['rect']==rect,name
assert control(audio,'IDC_ITEM_AUDIO_VOLUME_LABEL')['title']=='Volume, dB:'
assert next(c for c in settings['items'] if c['id']==1)['style']&0x20000
# Decode linked STRINGTABLE entries, including the exact Unicode private-use glyphs.
strings={}
for path,blob in resources.items():
 if path[0]!=6:continue
 at=0
 for i in range(16):
  length=struct.unpack_from('<H',blob,at)[0];at+=2
  strings[(path[1]-1)*16+i]=blob[at:at+length*2].decode('utf-16le');at+=length*2
for name,code in [('IDS_ICON_SOLID_STOP',0xE73B),('IDS_ICON_SOLID_PREVIOUS',0xF8AC),('IDS_ICON_SOLID_NEXT',0xF8AD),('IDS_ICON_SOLID_PLAY',0xF5B0),('IDS_ICON_SOLID_PAUSE',0xF8AE),('IDS_ICON_STOP',0xE71A),('IDS_ICON_SUB_WAIT',0xE823)]:
 assert strings[ids[name]]==chr(code),(name,strings.get(ids[name]))
for name,tip in [('ELAPSED','Elapsed time.'),('REMAINING','Remaining time.'),('TOTAL','Track duration.'),('PLAYLIST','Playlist duration.')]:
 assert strings[ids['IDS_TIP_MAIN_TIME_'+name]]==tip
for name,tip in {
 'FFMPEG':'Enter the folder that contains the FFmpeg DLLs.',
 'BROWSE':'Browse for the folder that contains the FFmpeg DLLs.',
 'SKIP_UNPLAYABLE':'Skip items with no output mode set or a playback error, and try the next item.',
 'STILL_SECONDS':'Set how long a still image plays. Fractional seconds are allowed.',
 'HOLD_LAST':'Keep the last video frame on screen until the audio ends. If unchecked, show black instead.',
 'SUB_ALL':'Extract all supported embedded subtitle tracks in one pass. If unchecked, extract only the requested tracks.',
 'LOGLEVEL':'Choose how much detail to record in the log.',
 'BUTTON_OUTLINE':'Use outlined playback icons.', 'BUTTON_SOLID':'Use filled playback icons.',
 'SD_ACTIVE_720':'Use a 720-pixel-wide active picture area for SD output.',
 'SD_ACTIVE_704':'Use a 704-pixel-wide active picture area with 8 black pixels on each side.',
}.items():
 assert strings[ids['IDS_TIP_SETTINGS_'+name]]==tip, name

project=Path(__file__).parents[1]/'CMakeLists.txt'
version=re.search(r'^project\(bmd_output VERSION ([\d.]+)',project.read_text(),re.M)[1]
manifest_version='.'.join((version.split('.')+['0']*4)[:4])
assert any(f'version="{manifest_version}"' in m for m in manifests)
print(json.dumps({'exe':binary.name,'machine':'x86-64','manifest':manifest_version,'static_resource_checks':'PASS','dialogs':dialogs},indent=2))
