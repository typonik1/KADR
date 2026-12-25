#include "main.cpp"
#include <iostream>
#include <stdexcept>
#define TEST(v) do {if(!(v))throw std::runtime_error(#v);}while(0)
struct DIB {
 HDC dc=CreateCompatibleDC(nullptr);void* raw{};HBITMAP bm;HGDIOBJ old;
 DIB(int w,int h){auto bi=bitmapInfo(w,h);bm=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&raw,nullptr,0);TEST(bm);old=SelectObject(dc,bm);}
 ~DIB(){SelectObject(dc,old);DeleteObject(bm);DeleteDC(dc);}
};
int compare(const char* label,int fmt,const BYTE* ref,int stride){
 OutputImage output;TEST(output.render());auto s=output.s;std::string bytes;TEST(encode(bytes,fmt,s));
 IStream* stream{};TEST(CreateStreamOnHGlobal(nullptr,TRUE,&stream)==S_OK);ULONG wrote;
 TEST(stream->Write(bytes.data(),ULONG(bytes.size()),&wrote)==S_OK);LARGE_INTEGER z{};stream->Seek(z,STREAM_SEEK_SET,nullptr);
 int diff=0,peak=0;long long sum=0;
 {Gdiplus::Bitmap decoded(stream);TEST(decoded.GetWidth()==unsigned(s.w)&&decoded.GetHeight()==unsigned(s.h));
 Gdiplus::BitmapData bd{};Gdiplus::Rect r(0,0,s.w,s.h);TEST(decoded.LockBits(&r,Gdiplus::ImageLockModeRead,PixelFormat32bppRGB,&bd)==Gdiplus::Ok);
 for(int y=0;y<s.h;y++)for(int x=0;x<s.w;x++){bool changed=false;for(int c=0;c<3;c++){
 int err=abs(int(((BYTE*)bd.Scan0)[y*bd.Stride+x*4+c])-int(ref[y*stride+x*4+c]));peak=std::max(peak,err);sum+=err;changed|=err!=0;}diff+=changed;}
 decoded.UnlockBits(&bd);}
 stream->Release();std::cout<<label<<" "<<s.w<<"x"<<s.h<<" mismatches="<<diff<<" max="<<peak<<" MAE="<<double(sum)/(s.w*s.h*3)<<std::endl;return diff;
}
#ifdef MODIFIED
// The picture after a partial refresh must be the one a complete rebuild() gives, byte for byte.
bool sameAsFullRebuild(){
 GdiFlush();std::vector<BYTE> got(pixels,pixels+size_t(screenW)*screenH*4);
 rebuild();GdiFlush();return std::memcmp(got.data(),pixels,got.size())==0;
}
bool holds(RECT outer,RECT inner){RECT both{};UnionRect(&both,&outer,&inner);return EqualRect(&both,&outer)!=0;}
Mark shape(Action kind,std::vector<POINT> path,int width,COLORREF color=RGB(226,48,48)){
 Mark m{};m.tool=kind;m.clip=box;m.style={color,width,FALSE};m.path=std::move(path);m.number=3;return m;
}
// One of each kind, overlapping: a mosaic over a frame and a line, a brush mosaic over an ellipse, a far neighbour.
std::vector<Mark> sampleMarks(int ox,int oy){
 auto at=[&](std::vector<POINT> p){for(auto& q:p){q.x+=ox;q.y+=oy;}return p;};
 return {shape(Outline,at({{30,30},{120,90}}),4),shape(Pen,at({{20,22},{60,70},{140,60},{200,112}}),5,RGB(20,120,240)),
  shape(Mosaic,at({{80,50},{170,120}}),6),shape(EllipseTool,at({{150,20},{240,80}}),3,RGB(30,170,60)),
  shape(Arrow,at({{40,122},{220,30}}),4,RGB(250,200,0)),shape(Highlighter,at({{12,100},{100,105},{250,96}}),12,RGB(255,235,60)),
  shape(StepTool,at({{200,100}}),24),shape(MosaicBrush,at({{120,12},{130,40},{180,70}}),18),shape(Outline,at({{5,5},{25,20}}),2)};
}
bool operator==(const POINT& a,const POINT& b){return a.x==b.x&&a.y==b.y;}
// What can be seen of a mark: its bounds inside the area it is clipped to.
RECT seen(const Mark& m){RECT r=markBounds(m),c=rectOf(m.clip),s{0,0,screenW,screenH},a{},b{};IntersectRect(&a,&r,&c);IntersectRect(&b,&a,&s);return b;}
// A point where pressing the mouse picks exactly this mark with the move tool.
bool grabPoint(size_t index,POINT& out){
 for(int y=box.y+12;y<box.y+box.h-12;y++)for(int x=box.x+12;x<box.x+box.w-12;x++){POINT p{x,y};
  if(!hits(marks[index],p,true)||hitCropResize(p))continue;
  bool above=false;for(size_t n=index+1;n<marks.size();n++)above|=hits(marks[n],p,true);
  if(!above){out=p;return true;}}
 return false;
}
const POINT dragSteps[]={{3,2},{9,-7},{-15,11},{40,25},{-60,-30},{7,7},{-2,-1},{120,-90},{-200,150},{11,4}};
// Moves every mark and resizes every resizable one, comparing with a complete rebuild.
int dragEverything(bool everyStep){
 int checks=0;
 for(size_t i=0;i<marks.size();i++){
  auto before=marks[i];tool=Region;selectedMark=selectedText=SIZE_MAX;POINT p{};TEST(grabPoint(i,p));
  for(int cancel=0;cancel<2;cancel++){
   rebuiltDirty={};beginDrag(p);TEST(gesture==Gesture::MoveMark&&movingIndex==i);
   for(auto s:dragSteps){trackPoint({p.x+s.x,p.y+s.y});if(everyStep){TEST(sameAsFullRebuild());checks++;}}
   TEST(sameAsFullRebuild());checks++;
   auto moved=marks[i];bool changed=moved.path.front().x!=before.path.front().x||moved.path.front().y!=before.path.front().y;TEST(changed);
   TEST(holds(rebuiltDirty,seen(before))&&holds(rebuiltDirty,seen(moved)));
   finishDrag(!cancel);TEST(gesture==Gesture::Idle);TEST(sameAsFullRebuild());checks++;
   if(cancel)TEST(marks[i].path.front().x==before.path.front().x&&marks[i].path.front().y==before.path.front().y);
   else{undoMark();TEST(marks[i].path.front().x==before.path.front().x&&marks[i].path.front().y==before.path.front().y);}
  }
  auto kind=marks[i].tool;if(kind!=Outline&&kind!=EllipseTool&&kind!=Mosaic)continue;
  tool=kind;selectedMark=i;selectedText=SIZE_MAX;
  for(int mask:handleMasks)for(int cancel=0;cancel<2;cancel++){
   auto gr=objectGrip(markBounds(marks[i]),mask);POINT g{(gr.left+gr.right)/2,(gr.top+gr.bottom)/2};TEST(gripAt(g)==mask);
   beginDrag(g);TEST(gesture==Gesture::ResizeText&&movingIndex==i);
   for(auto s:dragSteps){trackPoint({g.x+s.x,g.y+s.y});if(everyStep){TEST(sameAsFullRebuild());checks++;}}
   TEST(sameAsFullRebuild());checks++;
   finishDrag(!cancel);TEST(sameAsFullRebuild());checks++;
   if(cancel)TEST(marks[i].path==before.path);else{TEST(!(marks[i].path==before.path));undoMark();TEST(marks[i].path==before.path);}
  }
 }
 return checks;
}
double milliseconds(LARGE_INTEGER a,LARGE_INTEGER b){LARGE_INTEGER q{};QueryPerformanceFrequency(&q);return double(b.QuadPart-a.QuadPart)*1000/double(q.QuadPart);}
// Keeps the user's own registry value and puts it back when the test leaves, passed or failed.
struct Saved{
 const wchar_t* name;DWORD type=0,size=0;BYTE data[256]{};bool had=false;
 explicit Saved(const wchar_t* n):name(n){size=sizeof data;auto e=RegGetValueW(HKEY_CURRENT_USER,settingsKey,name,RRF_RT_ANY,&type,data,&size);
  TEST(e==ERROR_SUCCESS||e==ERROR_FILE_NOT_FOUND);had=e==ERROR_SUCCESS;}
 ~Saved(){if(had)RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,name,type,data,size);else RegDeleteKeyValueW(HKEY_CURRENT_USER,settingsKey,name);}
};
#endif
void run(){
 screenW=269;screenH=149;box={6,3,257,137};DIB reference(screenW,screenH),captured(screenW,screenH);
 frozenDC=captured.dc;pixels=(BYTE*)captured.raw;auto src=(BYTE*)reference.raw;
 for(int y=0;y<screenH;y++)for(int x=0;x<screenW;x++){
 auto p=src+(y*screenW+x)*4;p[0]=x%2?247:13;p[1]=(x+y)%237;p[2]=(x*7+y*13)%256;p[3]=0;}
 TEST(BitBlt(frozenDC,0,0,screenW,screenH,reference.dc,0,0,SRCCOPY|CAPTUREBLT));GdiFlush();
 auto off=4*(box.y*screenW+box.x);
 TEST(compare("pattern PNG",0,src+off,screenW*4)==0);TEST(compare("pattern JPG q100",1,src+off,screenW*4)>0);
 auto desktop=GetDC(nullptr);TEST(desktop);TEST(BitBlt(frozenDC,0,0,screenW,screenH,desktop,0,0,SRCCOPY|CAPTUREBLT));ReleaseDC(nullptr,desktop);GdiFlush();
 TEST(compare("desktop PNG",0,pixels+off,screenW*4)==0);
 Box start{100,100,320,180};std::cout<<"right +1..16 widths:";
 for(int delta=1;delta<=16;delta++){auto b=resizeBox(start,2,delta,0,1920,1080,1);std::cout<<" "<<b.w;
#ifdef MODIFIED
 TEST(b.w==320+delta&&b.x==100&&abs(b.h-b.w*9./16)<=0.5);
#endif
 }std::cout<<std::endl;
#ifdef MODIFIED
 // Every proportion gives an exact w:h in each drag direction and stays on the screen.
 TEST(ratioCount==6);
 for(int mode=1;mode<ratioCount;mode++){auto [a,b]=ratios[size_t(mode)];
  for(auto [ex,ey]:{std::pair{1731,977},std::pair{3,5},std::pair{1919,3},std::pair{7,1079}}){
   auto s=selection(960,540,ex,ey,1920,1080,mode);
   TEST(s.w>0&&s.h>0&&s.w*b==s.h*a&&s.x>=0&&s.y>=0&&s.x+s.w<=1920&&s.y+s.h<=1080);}
  auto full=selection(0,0,1920,1080,1920,1080,mode);std::cout<<a<<":"<<b<<" full HD -> "<<full.w<<"x"<<full.h<<std::endl;
  TEST(full.w*b==full.h*a&&(full.w+a>1920||full.h+b>1080));}
 {auto s=selection(0,0,1920,1080,1920,1080,1);TEST(s.w==1920&&s.h==1080);s=selection(0,0,1920,1080,1920,1080,3);TEST(s.w==1440&&s.h==1080);
  s=selection(0,0,1920,1080,1920,1080,4);TEST(s.w==810&&s.h==1080);s=selection(0,0,1920,1080,1920,1080,5);TEST(s.w==603&&s.h==1072);}
 {Box tall{100,100,180,320};
  for(int delta=1;delta<=16;delta++){auto b=resizeBox(tall,8,0,delta,1920,1080,5);TEST(b.h==320+delta&&b.y==100&&abs(b.w-b.h*9./16)<=0.5);}}
 // PDF holds the same pixels as PNG: the page stream is the PNG's own row data, never a JPEG.
 {std::vector<BYTE> desktopCopy(pixels,pixels+size_t(screenW)*screenH*4);std::memcpy(pixels,src,desktopCopy.size());
  OutputImage output;TEST(output.render());auto s=output.s;std::string png,jpg,pdf;TEST(encode(png,0,s)&&encode(jpg,1,s)&&encode(pdf,2,s));
  TEST(png.compare(1,3,"PNG")==0&&BYTE(jpg[0])==0xFF&&BYTE(jpg[1])==0xD8&&pdf.compare(0,5,"%PDF-")==0);
  TEST(pdf.find("/DCTDecode")==std::string::npos&&pdf.find("/FlateDecode")!=std::string::npos);
  bool rows=pdf.find("/Predictor 15")!=std::string::npos;
  std::cout<<"PNG "<<png.size()<<" bytes, JPG "<<jpg.size()<<" bytes, PDF "<<pdf.size()<<" bytes ("<<(rows?"PNG rows":"stored rows")<<")"<<std::endl;
  std::string plain(size_t(s.w)*3*s.h,char(0));
  for(int y=0;y<s.h;y++)for(int x=0;x<s.w;x++)for(int c=0;c<3;c++)plain[(size_t(y)*s.w+x)*3+c]=char(s.data[size_t(y)*s.stride+x*4+2-c]);
  auto stored=makePdf(zlibStored((const unsigned char*)plain.data(),plain.size()),s.w,s.h,false);
  TEST(pngIdat("x",1,1).empty()&&pngIdat(jpg,s.w,s.h).empty()&&pngIdat(png,s.w+1,s.h).empty());
  auto dump=[](const char* name,const std::string& d){FILE* f=fopen(name,"wb");TEST(f);fwrite(d.data(),1,d.size(),f);fclose(f);};
  dump("out.png",png);dump("out.pdf",pdf);dump("out-stored.pdf",stored);dump("out.rgb",plain);
  std::memcpy(pixels,desktopCopy.data(),desktopCopy.size());}
 box={0,0,screenW,screenH};original.assign(pixels,pixels+screenW*screenH*4);
 for(auto kind:{Outline,EllipseTool,Mosaic,TextTool}){
 Mark m{};m.tool=kind;m.clip=box;m.style.width=2;m.path={{45,46},{105,90}};m.font=defaultFont();m.text=L"Подпись";
 marks={m};tool=kind;selectedMark=selectedText=0;
 for(int mask:handleMasks){marks[0]=m;auto gr=objectGrip(markBounds(m),mask);
 POINT p{(gr.left+gr.right)/2,(gr.top+gr.bottom)/2};TEST(gripAt(p)==mask);
 beginDrag(p);TEST(gesture==Gesture::ResizeText);trackPoint({p.x+4,p.y+5});finishDrag(true);
 auto r=markBounds(marks[0]);TEST(r.left!=45||r.top!=46||r.right!=106||r.bottom!=91);
 undoMark();r=markBounds(marks[0]);TEST(r.left==45&&r.top==46&&r.right==106&&r.bottom==91);}
 }
 // Dragging a mark refreshes only the part of the picture that changed. The result must be the picture
 // a complete rebuild gives: after every mouse step, after the whole drag, after cancel and after undo.
 {int checks=0;
  box={0,0,screenW,screenH};fx={};marks=sampleMarks(0,0);history.clear();redoStack.clear();rebuild();
  // The comparison itself notices a picture that was not refreshed.
  {auto keep=marks[0];for(auto& q:marks[0].path)q.x+=7;TEST(!sameAsFullRebuild());marks[0]=keep;rebuild();TEST(sameAsFullRebuild());}
  checks+=dragEverything(true);checks+=dragEverything(false);
  // The same with processing switched on and a selection smaller than the screen.
  box={8,6,253,139};fx.bright=18;fx.contrast=-25;fx.sat=40;fx.sharp=30;marks=sampleMarks(4,3);history.clear();redoStack.clear();rebuild();
  TEST(!cached.empty()&&std::memcmp(pixels,original.data(),original.size())!=0);
  checks+=dragEverything(true);checks+=dragEverything(false);
  // Without the processed copy a partial refresh falls back to a complete one.
  {tool=Region;selectedMark=selectedText=SIZE_MAX;POINT p{};TEST(grabPoint(0,p));std::vector<BYTE>().swap(cached);rebuiltDirty={};
   beginDrag(p);trackPoint({p.x+9,p.y+6});RECT all{0,0,screenW,screenH};TEST(EqualRect(&rebuiltDirty,&all)&&!cached.empty());TEST(sameAsFullRebuild());
   rebuiltDirty={};trackPoint({p.x+20,p.y+1});TEST(!IsRectEmpty(&rebuiltDirty)&&!EqualRect(&rebuiltDirty,&all));TEST(sameAsFullRebuild());
   finishDrag(false);TEST(sameAsFullRebuild());checks+=3;}
  std::cout<<"partial refresh == complete rebuild: "<<checks<<" comparisons, 9 kinds of marks, with and without processing"<<std::endl;
  // What one mouse step costs while a frame is dragged on a 2560x1440 screen with nine other marks on it.
  {int keepW=screenW,keepH=screenH;HDC keepDC=frozenDC;BYTE* keepPixels=pixels;auto keepOriginal=original;double whole=0,part=0;
   {DIB big(2560,1440);screenW=2560;screenH=1440;frozenDC=big.dc;pixels=(BYTE*)big.raw;
    for(size_t i=0,n=size_t(screenW)*screenH;i<n;i++){auto q=pixels+i*4;q[0]=BYTE(i*7);q[1]=BYTE(i/size_t(screenW));q[2]=BYTE(i%251);q[3]=255;}
    original.assign(pixels,pixels+size_t(screenW)*screenH*4);box={0,0,screenW,screenH};fx={};
    marks={shape(Outline,{{400,300},{760,520}},4)};for(auto& other:sampleMarks(1500,900))marks.push_back(other);
    const int steps=30;auto start=marks[0];
    auto timed=[&](auto&& refresh){marks[0]=start;rebuild();GdiFlush();LARGE_INTEGER a{},b{};QueryPerformanceCounter(&a);
     for(int i=0;i<steps;i++){RECT before=markReach(marks[0]);for(auto& q:marks[0].path){q.x+=3;q.y+=2;}refresh(before);}
     GdiFlush();QueryPerformanceCounter(&b);return milliseconds(a,b)/steps;};
    whole=timed([&](RECT){rebuild();});part=timed([&](RECT before){rebuildMoved(before,marks[0]);});
    TEST(sameAsFullRebuild());marks.clear();}
   screenW=keepW;screenH=keepH;frozenDC=keepDC;pixels=keepPixels;original=std::move(keepOriginal);
   std::cout<<"frame drag step on 2560x1440: whole picture "<<whole<<" ms, changed part "<<part<<" ms"<<std::endl;TEST(part<whole);}
  marks.clear();fx={};std::vector<BYTE>().swap(cached);cachedBox={};history.clear();redoStack.clear();rebuiltDirty={};
  tool=Region;selectedMark=selectedText=SIZE_MAX;box={0,0,screenW,screenH};rebuild();
 }
 // The frame tool has its own button and all proportion chips are on the bar, wide or narrow.
 marks.clear();selectedMark=selectedText=SIZE_MAX;
 for(int wide:{1400,300})for(auto t:{Region,Outline,Arrow,TextTool}){tool=t;layoutBar(frozenDC,{0,0,wide,800});int frames=0,chips=0;
  for(auto& b:buttons){frames+=b.action==Outline;chips+=isRatioAction(b.action);TEST(b.area.right>b.area.left&&b.area.left>=0&&b.area.right<=wide);}
  TEST(frames==1&&chips==ratioCount);}
 box={};layoutBar(frozenDC,{0,0,1400,800});{int chips=0;for(auto& b:buttons)chips+=isRatioAction(b.action);TEST(chips==ratioCount);}box={0,0,screenW,screenH};
 // "Последняя область" is on the bar of an empty selection only when there is an area to return to.
 for(int wide:{1400,300})for(bool known:{false,true})for(bool chosen:{false,true}){
  lastAreaKnown=known;box=chosen?Box{0,0,screenW,screenH}:Box{};tool=Region;layoutBar(frozenDC,{0,0,wide,800});int last=0,chips=0,whole=0;
  for(auto& b:buttons){last+=b.action==LastArea;chips+=isRatioAction(b.action);whole+=b.action==FullScreen;TEST(b.area.right>b.area.left&&b.area.left>=0&&b.area.right<=wide);}
  TEST(last==int(known&&!chosen)&&chips==ratioCount&&whole==int(!chosen));}
 lastAreaKnown=false;box={0,0,screenW,screenH};
 marks.clear();tool=TextTool;layoutBar(frozenDC,{0,0,1400,800});int inksOnBar=0;for(auto& b:buttons)inksOnBar+=isInk(b.action);TEST(inksOnBar==5);
 Mark m{};m.tool=TextTool;m.clip=box;m.style.width=2;m.path={{45,46},{105,90}};m.font=defaultFont();m.text=L"Подпись";marks={m};selectedText=0;
 setInk(inks[3]);TEST(marks[0].style.color==inks[3]);undoMark();TEST(marks[0].style.color==m.style.color);
 instance=GetModuleHandleW(nullptr);WNDCLASSW c{};c.lpfnWndProc=overlayProc;c.hInstance=instance;c.lpszClassName=L"Kadr.RGBTest";TEST(RegisterClassW(&c));
 overlay=CreateWindowW(c.lpszClassName,L"",WS_POPUP,0,0,screenW,screenH,nullptr,nullptr,instance,nullptr);TEST(overlay);
 startTyping(overlay,{12,12});TEST(textEdit);for(auto ch:std::wstring(L"Первое слово"))SendMessageW(textEdit,WM_CHAR,ch,0);TEST(draft.text==L"Первое слово");TextCursorMap map;
 POINT pt{map.x(0,8),draft.path[0].y+2};selectWordAt(pt);DWORD aa=0,bb=0;SendMessageW(textEdit,EM_GETSEL,(WPARAM)&aa,(LPARAM)&bb);
 std::cout<<"word offsets="<<aa<<","<<bb<<std::endl;TEST(aa==7&&bb==12);SendMessageW(textEdit,EM_REPLACESEL,TRUE,(LPARAM)L"дело");TEST(inputText()==L"Первое дело");
 finishTyping(overlay,true);
 // The remembered area survives the registry, on a virtual screen whose origin is not 0,0.
 {Saved keepArea(L"LastArea"),keepFlag(L"HotkeyLastArea");int ox=originX,oy=originY;originX=-40;originY=25;Box area{31,17,120,64},got{};
  box=area;rememberArea();TEST(lastArea(got)&&got==area);
  box={};anchor={};cropEnd={};TEST(restoreArea());TEST(box==area&&anchor.x==31&&anchor.y==17&&cropEnd.x==151&&cropEnd.y==81);
  TEST(monitorPoint.x==originX+91&&monitorPoint.y==originY+49);
  // "Выделить заново" (D) drops the selection and keeps the marks; "Последняя область" (R) brings it back.
  size_t count=marks.size();TEST(count>0);selectedMark=0;command(overlay,NewArea);TEST(!box.w&&!box.h&&selectedMark==SIZE_MAX&&marks.size()==count);
  command(overlay,NewArea);TEST(!box.w);command(overlay,LastArea);TEST(box==area);
  SendMessageW(overlay,WM_KEYDOWN,'D',0);TEST(!box.w);SendMessageW(overlay,WM_KEYDOWN,'R',0);TEST(box==area&&marks.size()==count);
  // Arrow keys move the selection and Ctrl+arrows resize it. Without processing the picture does not depend on the
  // selection and is left alone; with processing it is redone. Either way it is the picture a complete rebuild gives.
  {auto keepMarks=marks;auto keepFx=fx;auto keepTool=tool;auto keepRatio=prefs.ratio;BYTE keys[256]{},held[256]{};TEST(GetKeyboardState(keys));
   tool=Region;selectedMark=selectedText=SIZE_MAX;prefs.ratio=0;box={0,0,screenW,screenH};marks=sampleMarks(0,0);
   for(int pass=0;pass<2;pass++){
    fx={};if(pass){fx.bright=18;fx.contrast=-25;}box=area;rebuild();GdiFlush();
    std::memcpy(held,keys,sizeof(held));held[VK_CONTROL]&=0x7f;held[VK_SHIFT]&=0x7f;TEST(SetKeyboardState(held));
    std::vector<BYTE> was(pixels,pixels+size_t(screenW)*screenH*4);
    SendMessageW(overlay,WM_KEYDOWN,VK_RIGHT,0);TEST(box==(Box{area.x+1,area.y,area.w,area.h}));TEST(sameAsFullRebuild());
    SendMessageW(overlay,WM_KEYDOWN,VK_DOWN,0);TEST(box==(Box{area.x+1,area.y+1,area.w,area.h}));TEST(sameAsFullRebuild());
    held[VK_CONTROL]|=0x80;TEST(SetKeyboardState(held));
    SendMessageW(overlay,WM_KEYDOWN,VK_RIGHT,0);TEST(box==(Box{area.x+1,area.y+1,area.w+1,area.h}));TEST(sameAsFullRebuild());
    SendMessageW(overlay,WM_KEYDOWN,VK_UP,0);TEST(box==(Box{area.x+1,area.y+1,area.w+1,area.h-1}));TEST(sameAsFullRebuild());
    GdiFlush();TEST((std::memcmp(was.data(),pixels,was.size())!=0)==(pass==1));
   }
   TEST(SetKeyboardState(keys));marks=keepMarks;fx=keepFx;tool=keepTool;prefs.ratio=keepRatio;box=area;rebuild();}
  // An area that no longer fits on the screens is not offered and changes nothing.
  box={200,100,120,64};rememberArea();TEST(!lastArea(got));box={5,5,10,10};TEST(!restoreArea()&&box==(Box{5,5,10,10}));
  command(overlay,LastArea);TEST(box==(Box{5,5,10,10}));originX=ox;originY=oy;
  // The switch in the settings is off until it is turned on, and is remembered.
  RegDeleteKeyValueW(HKEY_CURRENT_USER,settingsKey,L"HotkeyLastArea");TEST(!loadHotkeyLastArea());
  TEST(saveHotkeyLastArea(true)==ERROR_SUCCESS&&loadHotkeyLastArea());TEST(saveHotkeyLastArea(false)==ERROR_SUCCESS&&!loadHotkeyLastArea());
  box={0,0,screenW,screenH};}
 DestroyWindow(overlay);overlay=nullptr;
 std::cout<<"PASS Cyrillic word selection and replacement"<<std::endl;
 std::cout<<"PASS 32 object grips + undo; inline swatches; text recolor + undo"<<std::endl;
 std::cout<<"PASS exact 16:9, 1:1, 4:3, 3:4, 9:16; frame button on the bar; lossless PDF"<<std::endl;
 // The settings window of the Kadr.exe that lies beside this test: the new switch is in it, shows the
 // stored state, every caption fits its control and no control overlaps another or leaves the window.
 {wchar_t self[MAX_PATH]{};GetModuleFileNameW(nullptr,self,MAX_PATH);std::wstring exe(self);exe.resize(exe.find_last_of(L"\\/")+1);exe+=L"Kadr.exe";
  HMODULE program=LoadLibraryExW(exe.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);TEST(program);
  INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_HOTKEY_CLASS|ICC_STANDARD_CLASSES|ICC_BAR_CLASSES};InitCommonControlsEx(&cc);bool keepFlag=hotkeyLastArea;int texts=0;
  for(bool on:{true,false}){hotkeyLastArea=on;texts=0;HWND d=CreateDialogParamW(program,MAKEINTRESOURCEW(2),nullptr,settingsProc,0);TEST(d);
   TEST(GetDlgItem(d,109)&&GetDlgItem(d,107)&&GetDlgItem(d,101)&&GetDlgItem(d,IDOK)&&GetDlgItem(d,IDCANCEL));
   TEST((IsDlgButtonChecked(d,109)==BST_CHECKED)==on);
   RECT client{};GetClientRect(d,&client);HDC dc=GetDC(d);auto old=SelectObject(dc,(HFONT)SendMessageW(d,WM_GETFONT,0,0));std::vector<RECT> placed;
   for(HWND c=GetWindow(d,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){wchar_t kind[32]{},text[160]{};GetClassNameW(c,kind,32);GetWindowTextW(c,text,160);
    RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,d,(POINT*)&r,2);TEST(r.left>=0&&r.top>=0&&r.right<=client.right&&r.bottom<=client.bottom);
    for(auto& other:placed){RECT common{};TEST(!IntersectRect(&common,&other,&r));}placed.push_back(r);
    bool label=!lstrcmpiW(kind,L"Static"),button=!lstrcmpiW(kind,L"Button");if(!(label||button)||!text[0])continue;
    SIZE size{};GetTextExtentPoint32W(dc,text,lstrlenW(text),&size);bool tick=button&&(GetWindowLongW(c,GWL_STYLE)&BS_TYPEMASK)==BS_AUTOCHECKBOX;
    int room=r.right-r.left-(tick?GetSystemMetrics(SM_CXMENUCHECK)+6:button?8:0);
    if(size.cx>room||size.cy>r.bottom-r.top)std::cerr<<"caption of control "<<GetDlgCtrlID(c)<<" needs "<<size.cx<<"x"<<size.cy<<", has "<<room<<"x"<<r.bottom-r.top<<std::endl;
    TEST(size.cx<=room&&size.cy<=r.bottom-r.top);texts++;}
   SelectObject(dc,old);ReleaseDC(d,dc);TEST(texts==13);DestroyWindow(d);dialog=nullptr;}
  hotkeyLastArea=keepFlag;FreeLibrary(program);
  std::cout<<"settings window of Kadr.exe: switch present and follows the stored state, "<<texts<<" captions fit, no overlaps"<<std::endl;}
 // The whole path of the bound hot key, on the real screen: with the setting on the capture opens on the
 // remembered area, with it off it opens empty. The capture window appears for a moment several times.
 {Saved keepArea(L"LastArea");bool keepFlag=hotkeyLastArea;frozenDC=nullptr;pixels=nullptr;
  WNDCLASSW k{};k.style=CS_DBLCLKS;k.lpfnWndProc=overlayProc;k.hInstance=instance;k.lpszClassName=L"Kadr.Selection";k.hCursor=LoadCursorW(nullptr,IDC_CROSS);TEST(RegisterClassW(&k));
  RegDeleteKeyValueW(HKEY_CURRENT_USER,settingsKey,L"LastArea");
  hotkeyLastArea=true;hostProc(nullptr,WM_HOTKEY,1,0);TEST(overlay&&!box.w&&!box.h&&!lastAreaKnown);   // nothing remembered yet: empty
  Box area{screenW/4,screenH/4,screenW/2,screenH/3};box=area;rememberArea();endCapture();TEST(!overlay&&!pixels);
  hotkeyLastArea=false;hostProc(nullptr,WM_HOTKEY,1,0);TEST(overlay&&!box.w&&!box.h&&lastAreaKnown);
  layoutBar(frozenDC,{0,0,screenW,screenH});{int last=0;for(auto& b:buttons)last+=b.action==LastArea;TEST(last==1);}
  UpdateWindow(overlay);endCapture();
  hotkeyLastArea=true;hostProc(nullptr,WM_HOTKEY,1,0);TEST(overlay&&box==area&&lastAreaKnown);UpdateWindow(overlay);
  SendMessageW(overlay,WM_KEYDOWN,'D',0);TEST(!box.w&&!box.h);UpdateWindow(overlay);
  SendMessageW(overlay,WM_KEYDOWN,'R',0);TEST(box==area);UpdateWindow(overlay);endCapture();
  hostProc(nullptr,captureMsg,0,0);TEST(overlay&&!box.w&&!box.h);endCapture();   // the tray command still starts empty
  hostProc(nullptr,WM_APP+4,0,0);TEST(overlay&&box==area);endCapture();          // the tray "repeat" command, as before
  std::cout<<"hot key on a "<<screenW<<"x"<<screenH<<" screen: setting on -> "<<area.w<<"x"<<area.h<<" at "<<area.x<<","<<area.y<<"; setting off -> empty"<<std::endl;
  hotkeyLastArea=keepFlag;}
 std::cout<<"PASS partial refresh == complete rebuild; arrow keys; last area: bar button, R, D, settings switch, hot key"<<std::endl;
#endif
 frozenDC=nullptr;pixels=nullptr;
}
int main(){SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);Gdiplus::GdiplusStartupInput input;ULONG_PTR token;
 if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return 2;
 int result=0;try{run();}catch(std::exception& e){std::cerr<<"FAIL "<<e.what()<<std::endl;result=1;}Gdiplus::GdiplusShutdown(token);return result;}
