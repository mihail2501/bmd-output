#pragma once
// UI thread owns this object. The background thread alone owns the DLL session.
constexpr UINT WM_DIAGNOSTIC_READY=WM_APP+40;
#include "dialog_keyboard_win.hpp"
#include "diagnostic_controls_win.hpp"
#include "dialog_redraw_win.hpp"
static HWND diagnosticKeyboardWindow=nullptr;
static bmd::DialogKeyboardRouter diagnosticKeyboardRouter;
static LRESULT CALLBACK diagnosticKeyboardHook(int code,WPARAM wp,LPARAM lp){
 if(diagnostic_dialog_keyboard(diagnosticKeyboardRouter,diagnosticKeyboardWindow,code,lp))return 1;
 return CallNextHookEx(nullptr,code,wp,lp);
}
struct DiagnosticWindow {
 struct Result{std::uint64_t serial=0;J meta;std::vector<unsigned char> pixels;int w=0,h=0;std::string error;};
 ItemDialog* owner=nullptr;HWND window=nullptr;HHOOK hook=nullptr;BmdDiagnostic api=nullptr;DiagnosticSeekBar seek;bmd::win::HoverTips tips;WindowIcons icons;
 std::thread worker;std::mutex mutex;std::condition_variable changed;std::atomic<bool> closing{false};std::atomic<std::uint64_t> generation{0};
 std::string pending;std::uint64_t pendingSerial=0;std::unique_ptr<Result> completed;
 J applied,lastDraft,meta;std::string stage="output",lastError;std::vector<unsigned char> pixels;
 int width=0,height=0,zoom=2,sx=0,sy=0;double anchor=0,duration=0;std::int64_t frame=0,pendingFrame=-1;
 bool fitOnFirstImage=true,dirty=false,working=false,populating=false,drag=false,scrubbing=false;POINT dragStart{},dragScroll{};SIZE base{};std::map<int,RECT> controls;
 static constexpr int zn[7]={3,2,1,1,1,1,1},zd[7]={1,1,1,2,3,4,5};
 ~DiagnosticWindow(){closing=true;++generation;changed.notify_all();if(worker.joinable())worker.join();if(hook)UnhookWindowsHookEx(hook);if(diagnosticKeyboardWindow==window)diagnosticKeyboardWindow=nullptr;}
 static J crop(const J& item){J r=J::object();auto c=item.value("controls",J::object());for(int id:{IDC_ITEM_CROP,IDC_ITEM_CROP_PRECISE,IDC_ITEM_CROP_LEFT,IDC_ITEM_CROP_TOP,IDC_ITEM_CROP_RIGHT,IDC_ITEM_CROP_BOTTOM}){auto k=std::to_string(id);if(c.contains(k))r[k]=c[k];}return r;}
 static J other(J item){for(int id:{IDC_ITEM_CROP,IDC_ITEM_CROP_PRECISE,IDC_ITEM_CROP_LEFT,IDC_ITEM_CROP_TOP,IDC_ITEM_CROP_RIGHT,IDC_ITEM_CROP_BOTTOM})item["controls"].erase(std::to_string(id));return item;}
 J draft(){capture(*owner);rememberMode(*owner);auto item=owner->item;if(!item.contains("mode_spec"))throw std::runtime_error("Select an output mode before Preview");auto mode=item["mode_spec"];item=bmd::resolve_item_paths(runtimeSettings(item),root);J clean=J::object();
  for(auto& b:bindings)if((b.page==1&&b.id!=IDC_ITEM_OUTPUT_CONNECTION&&b.id!=IDC_ITEM_OUTPUT_RESOLUTION&&b.id!=IDC_ITEM_OUTPUT_RATE)||b.page==2||b.page==3||subtitleField(b.id)){auto k=std::to_string(b.id);if(item["controls"].contains(k))clean[k]=item["controls"][k];}
  return J{{"still_seconds",item.at("still_seconds")},{"hold_last",item.at("hold_last")},{"sd_active_pixels",item.at("sd_active_pixels")},{"still",item.value("still",false)},{"audio_index",item.value("audio_index",-1)},{"file",item.at("file")},{"controls",clean},{"mode_spec",mode},{"aspect",mode.value("width",0)>0&&mode.value("width",0)<=720?(selected(owner->pages[1],IDC_ITEM_SD_ASPECT)==1?"16:9":"4:3"):"auto"},{"source_fps",item.value("source_fps",0.0)},{"subtitle1_index",item.value("subtitle1_index",-2)},{"subtitle2_index",item.value("subtitle2_index",-2)}};
 }
 void status(){std::string s=working?"Rendering...":lastError.empty()?"":"Error: "+lastError;if(dirty)s+=(s.empty()?"":" | ")+std::string("Refresh required");if(s.empty()&&meta.contains("stages"))for(auto& r:meta["stages"])if(r.value("id","")==stage){s=r.value("detail","");break;}text(window,IDC_DIAG_STATUS,s);}
 void request(std::int64_t f=-1){if(applied.is_null())return;pendingFrame=f;working=true;lastError.clear();auto serial=++generation;J q={{"item",applied},{"stage",stage},{"time",anchor},{"frame",f},{"bob",IsDlgButtonChecked(window,IDC_DIAG_BOB)==BST_CHECKED}};{std::lock_guard<std::mutex> lock(mutex);pending=q.dump();pendingSerial=serial;}changed.notify_one();status();}
 void refresh(){
  auto current=draft();
  if(owner->item.value("file","")!=owner->probedFile){probe(owner->item);owner->probedFile=owner->item.value("file","");text(owner->pages[0],IDC_ITEM_SOURCE_INFO,bmd::source_info_line(owner->item.value("probe",J::object())));dependencies(*owner);current=draft();}
  applied=std::move(current);lastDraft=applied;dirty=false;request();
 }
 void poll(){auto current=draft();if(applied.is_null()){dirty=true;status();return;}dirty=other(current)!=other(applied);auto c=crop(current);if(c!=crop(lastDraft)){for(auto it=c.begin();it!=c.end();++it)applied["controls"][it.key()]=it.value();if(!scrubbing)request();}lastDraft=std::move(current);status();}
 void launch(){api=diagnosticFn;worker=std::thread([this]{void* handle=nullptr;struct Guard{BmdDiagnostic api;void*& h;~Guard(){api(&h,nullptr,nullptr);}}guard{api,handle};
  for(;;){std::string command;std::uint64_t serial;{std::unique_lock<std::mutex> lock(mutex);changed.wait(lock,[&]{return closing||!pending.empty();});if(closing)return;command.swap(pending);serial=pendingSerial;}
   auto result=std::make_unique<Result>();result->serial=serial;struct Context{DiagnosticWindow* self;Result* r;std::uint64_t serial;}context{this,result.get(),serial};BmdDiagnosticCallbacks cb{};cb.context=&context;
   cb.stop=[](void* p){auto& c=*static_cast<Context*>(p);return int(c.self->closing||c.self->generation.load()!=c.serial);};
   cb.image=[](void* p,const char* json,const unsigned char* bytes,int w,int h,int stride){auto& r=*static_cast<Context*>(p)->r;r.meta=J::parse(json);r.w=w;r.h=h;r.pixels.resize(std::size_t(w)*h*4);for(int y=0;y<h;++y)std::memcpy(r.pixels.data()+std::size_t(y)*w*4,bytes+std::size_t(y)*stride,w*4);};
   try{auto r=J::parse(api(&handle,command.c_str(),&cb));if(!r.value("ok",false)&&!r.value("cancelled",false))result->error=r.value("error","Diagnostic preview failed");}catch(const std::exception& e){result->error=e.what();}
   if(closing||generation.load()!=serial)continue;{std::lock_guard<std::mutex> lock(mutex);completed=std::move(result);}PostMessageW(window,WM_DIAGNOSTIC_READY,0,0);
  }});
 }
 SIZE scaled()const{return {std::max(1,width*zn[zoom]/zd[zoom]),std::max(1,height*zn[zoom]/zd[zoom])};}
 void scroll(){
  HWND h=GetDlgItem(window,IDC_DIAG_IMAGE);RECT r{};GetClientRect(h,&r);auto size=scaled();
  sx=bmd::diagnostic_pan(sx,size.cx,r.right);sy=bmd::diagnostic_pan(sy,size.cy,r.bottom);InvalidateRect(h,nullptr,FALSE);
 }
 void captureLayout(){RECT r{};GetClientRect(window,&r);base={r.right,r.bottom};for(HWND child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){RECT b{};GetWindowRect(child,&b);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&b),2);controls[GetDlgCtrlID(child)]=b;}}
 SIZE minimumClient()const{
  if(controls.empty())return base;
  RECT keep{0,0,0,48};MapDialogRect(window,&keep);auto image=controls.at(IDC_DIAG_IMAGE);
  return {base.cx,std::max(1L,base.cy-(image.bottom-image.top)+keep.bottom)};
 }
 void columns(){
  HWND list=GetDlgItem(window,IDC_DIAG_STAGES);if(!list||Header_GetItemCount(ListView_GetHeader(list))<int(bmd::diagnostic_columns.size()))return;
  int baseline=0,fixed=0;auto dpi=bmd::win::window_dpi(window);
  for(int value:bmd::diagnostic_columns)baseline+=MulDiv(value,dpi,96);
  const int method=int(bmd::diagnostic_columns.size())-1;
  for(int i=0;i<method;++i)fixed+=ListView_GetColumnWidth(list,i);
  RECT r{};GetClientRect(window,&r);
  ListView_SetColumnWidth(list,method,std::max(MulDiv(bmd::diagnostic_columns.back(),dpi,96),baseline-fixed+int(r.right-base.cx)));
 }
 void layout(){if(controls.empty())return;diagnostic_layout_controls(window,controls,base);columns();scroll();bmd::redraw_resized_dialog(window);}
 void fit(){
  if(controls.empty()||!width)return;
  if(IsZoomed(window))ShowWindow(window,SW_RESTORE);
  auto image=controls.at(IDC_DIAG_IMAGE);auto size=scaled();auto minimum=minimumClient();
  RECT imageClient{},imageOuter{};auto picture=GetDlgItem(window,IDC_DIAG_IMAGE);GetClientRect(picture,&imageClient);GetWindowRect(picture,&imageOuter);
  auto wanted=bmd::diagnostic_fit_client(base.cx,base.cy,image.right-image.left,image.bottom-image.top,
   imageOuter.right-imageOuter.left-imageClient.right,imageOuter.bottom-imageOuter.top-imageClient.bottom,size.cx,size.cy,minimum.cx,minimum.cy);
  RECT r{0,0,wanted.width,wanted.height};bmd::win::adjust_window_rect(&r,DWORD(GetWindowLongPtrW(window,GWL_STYLE)),FALSE,DWORD(GetWindowLongPtrW(window,GWL_EXSTYLE)),bmd::win::window_dpi(window));
  MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi);RECT old{};GetWindowRect(window,&old);
  int w=std::min(r.right-r.left,mi.rcWork.right-mi.rcWork.left),h=std::min(r.bottom-r.top,mi.rcWork.bottom-mi.rcWork.top);
  SetWindowPos(window,nullptr,std::clamp(int(old.left),int(mi.rcWork.left),int(mi.rcWork.right)-w),std::clamp(int(old.top),int(mi.rcWork.top),int(mi.rcWork.bottom)-h),w,h,SWP_NOZORDER|SWP_NOACTIVATE);
 }
 std::string totalText()const{auto total=meta.value("total",0ULL);return total?(meta.value("total_exact",false)?"":"~")+std::to_string(total):"?";}
 static std::string timeText(double time){
  auto milliseconds=static_cast<long long>(std::llround(std::max(0.0,time)*1000));std::ostringstream out;
  out<<clockText(double(milliseconds/1000))<<"."<<std::setfill('0')<<std::setw(3)<<milliseconds%1000;return out.str();
 }
 void frameText(std::int64_t value){
  SendDlgItemMessageW(window,IDC_DIAG_FRAME_SPIN,UDM_SETPOS32,0,std::clamp<std::int64_t>(value+1,1,INT_MAX));
  text(window,IDC_DIAG_FRAME,std::to_string(value+1));
 }
 void seekHint(int position){
  double time=bmd::seek_bar_time(position,duration);int num=meta.value("fps_num",0),den=meta.value("fps_den",1);bool bob=meta.value("bob",false);
  if(meta.contains("stages"))for(auto& row:meta["stages"])if(row.value("id","")==stage){
   num=row.value("fps_num",0);den=row.value("fps_den",1);auto scan=row.value("scan","");
   bob=IsDlgButtonChecked(window,IDC_DIAG_BOB)==BST_CHECKED&&(scan=="TFF"||scan=="BFF");if(bob)num*=2;break;
  }
  auto estimate=bmd::diagnostic_frame_estimate(time,num,den,stage==meta.value("stage","")&&bob==meta.value("bob",false)?meta.value("total",0ULL):0);
  std::string label=estimate>=0?"~"+std::to_string(estimate+1):"?";
  text(window,IDC_DIAG_TIME,timeText(time));
  if(estimate>=0)frameText(estimate);
  SetWindowTextW(window,wide("Seek position: "+label+"/"+totalText()+" - Diagnostic preview").c_str());
 }
 void seekTrack(int position){
  if(!scrubbing){scrubbing=true;++generation;working=false;pendingFrame=-1;}
  seekHint(position);
 }
 void seekCommit(int position){scrubbing=false;anchor=bmd::seek_bar_time(position,duration);seekHint(position);request();}
 static std::string ratio(std::int64_t a,std::int64_t b){if(a<=0||b<=0)return "?";auto g=std::gcd(a,b);return std::to_string(a/g)+":"+std::to_string(b/g);}
 void table(){HWND list=GetDlgItem(window,IDC_DIAG_STAGES);populating=true;SendMessageW(list,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(list);int at=0,pick=-1;
  for(auto& r:meta["stages"]){auto title=wide(r.value("name",""));LVITEMW v{};v.mask=LVIF_TEXT;v.iItem=at;v.pszText=title.data();ListView_InsertItem(list,&v);int w=r.value("width",0),h=r.value("height",0),sn=r.value("sar_num",0),sd=r.value("sar_den",1),rn=r.value("fps_num",0),rd=r.value("fps_den",1);auto scan=r.value("scan","?");std::ostringstream fps;if(r.value("vfr",false))fps<<"VFR ~";if(rn>0&&rd>0)fps<<std::fixed<<std::setprecision(3)<<double(rn)/rd;else fps<<'?';if((scan=="TFF"||scan=="BFF")&&rn>0&&rd>0)fps<<" / "<<std::fixed<<std::setprecision(3)<<2.0*rn/rd<<" fields";
   std::vector<std::string> values={std::to_string(w)+" x "+std::to_string(h),fps.str(),scan,ratio(sn,sd)+" / "+ratio(std::int64_t(w)*sn,std::int64_t(h)*sd),r.value("chroma",""),r.value("detail","")};for(int c=0;c<int(values.size());++c){auto s=wide(values[c]);ListView_SetItemText(list,at,c+1,s.data());}if(r.value("id","")==stage)pick=at;++at;}
  if(pick>=0)ListView_SetItemState(list,pick,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);SendMessageW(list,WM_SETREDRAW,TRUE,0);InvalidateRect(list,nullptr,FALSE);populating=false;
 }
 void receive(){std::unique_ptr<Result> r;{std::lock_guard<std::mutex> lock(mutex);r.swap(completed);}if(!r||r->serial!=generation.load())return;working=false;if(!r->error.empty()){lastError=r->error;log("Diagnostic preview: "+lastError+"\n");status();return;}if(r->pixels.empty()){status();return;}
  meta=std::move(r->meta);pixels=std::move(r->pixels);width=r->w;height=r->h;stage=meta.value("stage","output");anchor=meta.value("anchor",anchor);duration=meta.value("duration",0.0);frame=meta.value("frame",0LL);pendingFrame=-1;table();EnableWindow(GetDlgItem(window,IDC_DIAG_BOB),meta.value("bob_available",false));std::string count=totalText();SetWindowTextW(window,wide("Current position: "+std::to_string(frame+1)+"/"+count+" - Diagnostic preview").c_str());frameText(frame);
  std::string time=timeText(meta.value("time",0.0));if(meta.value("bob",false))time+=" | "+meta.value("field",std::string())+" field";
  text(window,IDC_DIAG_TIME,time);EnableWindow(GetDlgItem(window,IDC_DIAG_SEEK),duration>0);
  SendDlgItemMessageW(window,IDC_DIAG_SEEK,TBM_SETPOS,TRUE,bmd::seek_bar_position(anchor,duration));if(fitOnFirstImage){fitOnFirstImage=false;fit();}scroll();status();
 }
 void step(int amount){request(std::max<std::int64_t>(0,(pendingFrame>=0?pendingFrame:frame)+amount));}
 void paint(HWND h,HDC target){RECT r{};GetClientRect(h,&r);if(r.right<1||r.bottom<1)return;HDC dc=CreateCompatibleDC(target);HBITMAP bitmap=CreateCompatibleBitmap(target,r.right,r.bottom);if(!dc||!bitmap){if(dc)DeleteDC(dc);if(bitmap)DeleteObject(bitmap);return;}auto old=SelectObject(dc,bitmap);FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));if(!pixels.empty()){auto size=scaled();BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;SetStretchBltMode(dc,zd[zoom]>1?HALFTONE:COLORONCOLOR);SetBrushOrgEx(dc,0,0,nullptr);StretchDIBits(dc,size.cx<r.right?(r.right-size.cx)/2:-sx,size.cy<r.bottom?(r.bottom-size.cy)/2:-sy,size.cx,size.cy,0,0,width,height,pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);}BitBlt(target,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);}
 static LRESULT CALLBACK imageProc(HWND h,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){auto& s=*reinterpret_cast<DiagnosticWindow*>(data);if(m==WM_ERASEBKGND)return 1;if(m==WM_PAINT){PAINTSTRUCT p{};auto dc=BeginPaint(h,&p);s.paint(h,dc);EndPaint(h,&p);return 0;}
  if(m==WM_LBUTTONDOWN){SetFocus(h);SetCapture(h);s.drag=true;s.dragStart={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};s.dragScroll={s.sx,s.sy};return 0;}if(m==WM_MOUSEMOVE&&s.drag){s.sx=s.dragScroll.x-GET_X_LPARAM(lp)+s.dragStart.x;s.sy=s.dragScroll.y-GET_Y_LPARAM(lp)+s.dragStart.y;s.scroll();return 0;}if(m==WM_LBUTTONUP){s.drag=false;if(GetCapture()==h)ReleaseCapture();return 0;}if(m==WM_CAPTURECHANGED)s.drag=false;
  if(m==WM_MOUSEWHEEL){int& pos=(GetKeyState(VK_SHIFT)&0x8000)?s.sx:s.sy;pos-=GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*48;s.scroll();return 0;}if(m==WM_NCDESTROY)RemoveWindowSubclass(h,imageProc,id);return DefSubclassProc(h,m,wp,lp);
 }
 static INT_PTR CALLBACK proc(HWND h,UINT m,WPARAM wp,LPARAM lp){auto* s=reinterpret_cast<DiagnosticWindow*>(GetWindowLongPtrW(h,GWLP_USERDATA));try{
  if(m==WM_INITDIALOG){s=reinterpret_cast<DiagnosticWindow*>(lp);SetWindowLongPtrW(h,GWLP_USERDATA,lp);s->window=h;s->owner->diagnostic=h;
   s->icons.set(h,IDI_BMD_DIAGNOSTIC);
   diagnostic_frame_buddy(h);SendDlgItemMessageW(h,IDC_DIAG_STATUS,WM_SIZE,0,0);s->captureLayout();s->tips.init(h,instance);s->tips.add(bmd::win::tooltip_bindings::diagnostic);combo(h,IDC_DIAG_ZOOM,{"3:1","2:1","1:1","1:2","1:3","1:4","1:5"});select(h,IDC_DIAG_ZOOM,2);text(h,IDC_DIAG_FRAME,"1");SendDlgItemMessageW(h,IDC_DIAG_SEEK,TBM_SETRANGE,TRUE,MAKELPARAM(0,bmd::seek_bar_max));s->seek.attach(GetDlgItem(h,IDC_DIAG_SEEK));EnableWindow(GetDlgItem(h,IDC_DIAG_SEEK),FALSE);SetWindowSubclass(GetDlgItem(h,IDC_DIAG_IMAGE),imageProc,1,reinterpret_cast<DWORD_PTR>(s));HWND list=GetDlgItem(h,IDC_DIAG_STAGES);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);int n=0;for(auto title:{L"Stage",L"Raster",L"FPS / Fields",L"Scan",L"SAR / DAR",L"Chroma",L"Method"}){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.cx=MulDiv(bmd::diagnostic_columns[n],bmd::win::window_dpi(h),96);c.pszText=const_cast<wchar_t*>(title);ListView_InsertColumn(list,n++,&c);}s->columns();diagnosticKeyboardWindow=h;s->hook=SetWindowsHookExW(WH_MSGFILTER,diagnosticKeyboardHook,nullptr,GetCurrentThreadId());s->launch();SetTimer(h,1,300,nullptr);s->refresh();return TRUE;}
  if(!s)return FALSE;if(m==WM_DIAGNOSTIC_READY){s->receive();return TRUE;}if(m==WM_TIMER){s->poll();return TRUE;}if(m==WM_SIZE){s->layout();return TRUE;}
  if(m==WM_GETMINMAXINFO){if(s->controls.empty())return FALSE;auto minimum=s->minimumClient();RECT r{0,0,minimum.cx,minimum.cy};bmd::win::adjust_window_rect(&r,DWORD(GetWindowLongPtrW(h,GWL_STYLE)),FALSE,DWORD(GetWindowLongPtrW(h,GWL_EXSTYLE)),bmd::win::window_dpi(h));r.right-=r.left;r.bottom-=r.top;MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&mi);auto* mm=reinterpret_cast<MINMAXINFO*>(lp);mm->ptMinTrackSize={std::min(r.right,mi.rcWork.right-mi.rcWork.left),std::min(r.bottom,mi.rcWork.bottom-mi.rcWork.top)};return TRUE;}
  if(m==WM_DPICHANGED){auto* r=reinterpret_cast<RECT*>(lp);SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);return TRUE;}
  if(m==WM_NOTIFY){auto* n=reinterpret_cast<NMHDR*>(lp);if(n->idFrom==IDC_DIAG_STAGES&&n->code==LVN_ITEMCHANGED&&!s->populating){int i=ListView_GetNextItem(GetDlgItem(h,IDC_DIAG_STAGES),-1,LVNI_SELECTED);if(i>=0&&s->meta.contains("stages")&&i<int(s->meta["stages"].size())){auto id=s->meta["stages"][i].value("id","");if(id!="preview-bob"&&id!=s->stage){s->stage=id;s->request();}}return TRUE;}}
  if(m==WM_HSCROLL&&reinterpret_cast<HWND>(lp)==GetDlgItem(h,IDC_DIAG_SEEK)){
   int code=LOWORD(wp),position=int(SendDlgItemMessageW(h,IDC_DIAG_SEEK,TBM_GETPOS,0,0));
   if(code==TB_LINEUP||code==TB_LINEDOWN)s->step(code==TB_LINEUP?-1:1);
   else if(code==TB_ENDTRACK)s->seekCommit(position);
   else if(code==TB_THUMBTRACK||code==TB_THUMBPOSITION||code==TB_PAGEUP||code==TB_PAGEDOWN||code==TB_TOP||code==TB_BOTTOM)s->seekTrack(position);
   return TRUE;
  }
  if(m==WM_COMMAND)switch(LOWORD(wp)){case IDC_DIAG_PREV10:s->step(-10);return TRUE;case IDC_DIAG_PREV:s->step(-1);return TRUE;case IDC_DIAG_NEXT:s->step(1);return TRUE;case IDC_DIAG_NEXT10:s->step(10);return TRUE;case IDC_DIAG_GOTO:{auto input=text(h,IDC_DIAG_FRAME);std::size_t used=0;auto f=std::stoll(input,&used);if(used!=input.size()||f<1)throw std::runtime_error("Frame numbers start at 1");s->request(f-1);return TRUE;}case IDC_DIAG_REFRESH:s->refresh();return TRUE;case IDC_DIAG_BOB:s->request();return TRUE;case IDC_DIAG_FIT:s->fit();return TRUE;case IDC_DIAG_ZOOM:if(HIWORD(wp)==CBN_SELCHANGE){s->zoom=std::clamp(selected(h,IDC_DIAG_ZOOM),0,6);s->scroll();}return TRUE;case IDOK:if(GetFocus()==GetDlgItem(h,IDC_DIAG_FRAME))SendMessageW(h,WM_COMMAND,IDC_DIAG_GOTO,0);return TRUE;case IDCANCEL:DestroyWindow(h);return TRUE;}
  if(m==WM_CLOSE){DestroyWindow(h);return TRUE;}if(m==WM_DESTROY){s->tips.reset();KillTimer(h,1);s->closing=true;++s->generation;s->changed.notify_all();if(s->worker.joinable())s->worker.join();s->owner->diagnostic=nullptr;return TRUE;}if(m==WM_NCDESTROY){SetWindowLongPtrW(h,GWLP_USERDATA,0);delete s;return FALSE;}
 }catch(const std::exception& e){if(s){s->lastError=e.what();s->status();}else error(h,e);}return FALSE;}
};
static void showDiagnostic(ItemDialog& owner){if(owner.diagnostic){ShowWindow(owner.diagnostic,SW_SHOW);SetForegroundWindow(owner.diagnostic);return;}load(config.value("ffmpeg_folder","ffmpeg"));auto* s=new DiagnosticWindow;s->owner=&owner;HWND h=CreateDialogParamW(instance,MAKEINTRESOURCEW(IDD_DIAGNOSTIC),owner.pages[0],DiagnosticWindow::proc,reinterpret_cast<LPARAM>(s));if(!h)throw std::runtime_error("Cannot create diagnostic preview");RECT r{};GetWindowRect(h,&r);restore(h,J::array({r.left,r.top,r.right-r.left,r.bottom-r.top}));ShowWindow(h,SW_SHOW);}
