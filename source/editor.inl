#include "marks.inl"
enum class Gesture { Idle, Select, ResizeCrop, MoveCrop, MoveMark, ResizeText, Draw };
Gesture gesture=Gesture::Idle;
Action tool=Region;
Mark pending{},moveOriginal{};
size_t movingIndex=0,selectedMark=SIZE_MAX;
int cropResizeMask=0,hoveredAction=-1;
POINT cropEnd{},monitorPoint{},dragStart{};
Box previousCrop{};
#include "tools.inl"
#include "inline-text.inl"
struct Button {Action action;std::wstring text;RECT area;};
std::vector<Button> buttons;
HDC shadedDC{},frameDC{};
HBITMAP shaded{},frameBitmap{};
HGDIOBJ oldShade{},oldFrame{};
HFONT editorFont{};
RECT barBounds{},ratioGroup{},paintedBadge{},paintedLoupe{},paintedMark{};
Box paintedBox{};
POINT hoverPt{};bool hoverValid=false;
HWND notice{};
int editorDpi=96;
int scale(int n){return MulDiv(n,editorDpi,96);}
void dismissNotice(){
    KillTimer(host,2);
    if(notice)DestroyWindow(notice);
    notice=nullptr;
}
void notifySuccess(const std::wstring& message){
    dismissNotice();
    POINT pt;GetCursorPos(&pt);MONITORINFO mi{};mi.cbSize=sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST),&mi);
    int width=std::min<int>(480,mi.rcWork.right-mi.rcWork.left);
    notice=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_CLIENTEDGE,
        L"STATIC",message.c_str(),WS_POPUP|SS_CENTER|SS_CENTERIMAGE|SS_ENDELLIPSIS,
        mi.rcWork.right-width-8,mi.rcWork.bottom-60,width,48,host,nullptr,instance,nullptr);
    if(!notice){MessageBoxW(host,message.c_str(),title,MB_OK);return;}
    SendMessageW(notice,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),FALSE);
    SetWindowPos(notice,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    UpdateWindow(notice);SetTimer(host,2,4500,nullptr);
}
void clearEditor(){
    paintRegion=nullptr;closeTyping();selectedText=SIZE_MAX;selectedMark=SIZE_MAX;cropResizeMask=0;hoveredAction=-1;
    if(oldFrame)SelectObject(frameDC,oldFrame);
    if(frameBitmap)DeleteObject(frameBitmap);
    if(frameDC)DeleteDC(frameDC);
    if(editorFont)DeleteObject(editorFont);
    frameDC=nullptr;frameBitmap=nullptr;oldFrame=nullptr;editorFont=nullptr;history.clear();redoStack.clear();moveOriginal={};
    if(oldShade)SelectObject(shadedDC,oldShade);
    if(shaded)DeleteObject(shaded);
    if(shadedDC)DeleteDC(shadedDC);
    shadedDC=nullptr;oldShade=nullptr;shaded=nullptr;
    std::vector<BYTE>().swap(cached);std::vector<BYTE>().swap(original);marks.clear();pending={};buttons.clear();
}
bool prepareEditor(){
    clearEditor();editorDpi=GetDeviceCaps(frozenDC,LOGPIXELSX);
    try {original.assign(pixels,pixels+size_t(screenW)*screenH*4);}
    catch(const std::bad_alloc&){return false;}
    auto info=bitmapInfo(screenW,screenH);void* raw=nullptr;
    shadedDC=CreateCompatibleDC(frozenDC);
    shaded=CreateDIBSection(frozenDC,&info,DIB_RGB_COLORS,&raw,nullptr,0);
    if(!shaded||!shadedDC){clearEditor();return false;}
    frameDC=CreateCompatibleDC(frozenDC);frameBitmap=CreateCompatibleBitmap(frozenDC,screenW,screenH);
    if(!frameDC||!frameBitmap){clearEditor();return false;}
    oldFrame=SelectObject(frameDC,frameBitmap);
    editorFont=CreateFontW(-scale(14),0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    oldShade=SelectObject(shadedDC,shaded);
    auto dst=static_cast<DWORD*>(raw);auto src=reinterpret_cast<DWORD*>(pixels);
    for(size_t i=0;i<size_t(screenW)*screenH;i++)dst[i]=(src[i]>>1)&0x007f7f7f;
    GetCursorPos(&monitorPoint);tool=Region;gesture=Gesture::Idle;
    hoverValid=false;paintedBox={};paintedBadge={};paintedLoupe={};paintedMark={};rebuiltDirty={};return true;
}
void endCapture(){
    dragging=false;gesture=Gesture::Idle;HWND w=overlay;overlay=nullptr;
    closeTyping();if(w)DestroyWindow(w);
    clearEditor();releaseFrame();
}
RECT activeMonitor(){
    POINT ref=(box.w&&box.h)?POINT{originX+box.x+box.w/2,originY+box.y+box.h/2}:monitorPoint;
    MONITORINFO mi{};mi.cbSize=sizeof(mi);GetMonitorInfoW(MonitorFromPoint(ref,MONITOR_DEFAULTTONEAREST),&mi);
    RECT r=mi.rcMonitor;OffsetRect(&r,-originX,-originY);return r;
}
constexpr const wchar_t* toolNames[]={
    L"Переместить",L"Кисть",L"Рамка",L"Стрелка",L"Мозаика",L"Мозаика-кисть",
    L"Маркер",L"Эллипс",L"Шаг",L"Текст"
};
bool isRatioAction(Action a){return a>=RatioFree&&a<=Ratio916;}
const wchar_t* ratioChipNames[]={L"Свободно",L"16:9",L"1:1",L"4:3",L"3:4",L"9:16"};
static_assert(std::size(ratioChipNames)==ratios.size()&&int(Ratio916)-int(RatioFree)+1==ratioCount);
bool plainButton(Action a){return a==TextSize||a==TextBold||a==TextBg||isRatioAction(a);}
constexpr COLORREF inks[]={RGB(255,255,255),RGB(16,16,16),RGB(249,83,86),RGB(255,214,44),RGB(64,160,255)};
bool isInk(Action a){return a>=Ink0&&a<=Ink4;}
void setInk(COLORREF c){
    if(tool==TextTool){
        textColor=c;
        if(textEdit){draft.style.color=c;SetFocus(textEdit);}
        else if(textSelected()){auto old=marks[selectedText];marks[selectedText].style.color=c;
            if(old.style.color!=c)pushChange(Op::Modify,selectedText,old,marks[selectedText]);}
    }else if(hasStyle(tool)){
        styles[tool].color=c;styles[tool].tinted=TRUE;storeStyles();
        if(selectedMark<marks.size()&&marks[selectedMark].tool==tool){
            auto old=marks[selectedMark];auto& m=marks[selectedMark];
            m.style.color=c;m.style.tinted=TRUE;pushChange(Op::Modify,selectedMark,old,m);rebuild();
        }
    }
}
void layoutBar(HDC dc,RECT mon){
    buttons.clear();barBounds={};ratioGroup={};
    if(gesture!=Gesture::Idle)return;
    bool ready=box.w&&box.h;
    auto add=[](Action a,const std::wstring& s){buttons.push_back({a,s,{}});};
    auto addRatios=[&](){for(int i=0;i<ratioCount;i++)add(Action(RatioFree+i),ratioChipNames[i]);};
    if(ready){
        addRatios();
        // The frame is the most used tool, so it has its own button; the menu holds the rest.
        add(Outline,toolNames[Outline]);
        add(ToolMenu,tool==Region||tool==Outline?L"Разметка ▾":std::wstring(toolNames[tool])+L" ▾");
        if(tool==TextTool){
            auto f=activeFont();
            add(TextFont,f.lfFaceName);add(TextSize,std::to_wstring(abs(f.lfHeight))+L" px");
            add(TextBold,L"Ж");add(TextBg,L"Фон");add(TextColor,L"Цвет");
        }
        if(tool!=Region){
            for(int i=0;i<5;i++)add(Action(Ink0+i),L"");
            if(tool!=TextTool)add(StyleColor,L"Цвет…");
        }
        if(tool!=TextTool)add(EffectsTool,L"Обработка");
        add(MoreMenu,L"Ещё");add(Save,std::wstring(L"Сохранить ")+formats[prefs.format]);add(Copy,L"В буфер");
    }else{add(FullScreen,L"Весь экран");if(lastAreaKnown)add(LastArea,L"Последняя область");addRatios();add(Cancel,L"Закрыть");}
    int pad=scale(4),gap=scale(2),margin=scale(8),h=scale(32),x=0,y=0,width=0;
    int avail=std::max<int>(1,mon.right-mon.left-2*(margin+pad));
    for(size_t i=0;i<buttons.size();++i){
        auto& item=buttons[i];
        if(item.action==RatioFree&&i+size_t(ratioCount)<=buttons.size()){
            // The proportion chips are one segmented control: they wrap together, without gaps.
            int widths[ratioCount]{},total=0;
            for(int k=0;k<ratioCount;k++){
                SIZE cs{};const auto& c=buttons[i+size_t(k)];
                GetTextExtentPoint32W(dc,c.text.c_str(),int(c.text.size()),&cs);
                widths[k]=std::max<int>(scale(38),int(cs.cx)+scale(18));total+=widths[k];
            }
            if(x&&x+total>avail){x=0;y+=h+gap;}
            if(total>avail){for(int k=0;k<ratioCount;k++)widths[k]=avail*(k+1)/ratioCount-avail*k/ratioCount;total=avail;}
            int inset=scale(3),gx=x;
            for(int k=0;k<ratioCount;k++){buttons[i+size_t(k)].area={x,y+inset,x+widths[k],y+h-inset};x+=widths[k];}
            ratioGroup={gx,y,x,y+h};width=std::max(width,x);x+=gap;i+=size_t(ratioCount-1);continue;
        }
        SIZE sz{};GetTextExtentPoint32W(dc,item.text.c_str(),int(item.text.size()),&sz);
        int bw=std::min(avail,int(sz.cx)+scale(plainButton(item.action)?16:36));
        if(isInk(item.action))bw=scale(23);
        if(x&&x+bw>avail){x=0;y+=h+gap;}
        item.area={x,y,x+bw,y+h};width=std::max(width,x+bw);x+=bw+gap;
    }
    width+=2*pad;int height=y+h+2*pad;
    int left=std::clamp<int>(ready?box.x:mon.left+margin,mon.left+margin,std::max<int>(mon.left+margin,mon.right-margin-width));
    int top=mon.top+margin;
    if(ready){top=box.y+box.h+margin;
        if(top+height>mon.bottom-margin)top=box.y-margin-height;
        if(top<mon.top+margin)top=mon.bottom-margin-height;
        top=std::max<int>(mon.top+margin,top);}
    barBounds={left,top,left+width,top+height};
    for(auto& item:buttons)OffsetRect(&item.area,left+pad,top+pad);
    if(!IsRectEmpty(&ratioGroup))OffsetRect(&ratioGroup,left+pad,top+pad);
}
void layoutButtons(HDC dc){layoutBar(dc,activeMonitor());}
void rounded(HDC dc,RECT r,COLORREF color,int radius){
    auto pen=SelectObject(dc,GetStockObject(NULL_PEN)),brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc,color);RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,radius,radius);
    SelectObject(dc,brush);SelectObject(dc,pen);
}
void icon(HDC dc,const Button& b,COLORREF tint){
    using namespace Gdiplus;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);clipToPaint(g);
    g.TranslateTransform(float(b.area.left+scale(8)),float((b.area.top+b.area.bottom)/2-scale(9)));
    g.ScaleTransform(scale(18)/18.f,scale(18)/18.f);
    Color c(255,GetRValue(tint),GetGValue(tint),GetBValue(tint));Gdiplus::Pen p(c,1.7f);SolidBrush solid(c);
    p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);p.SetLineJoin(LineJoinRound);
    auto line=[&](int a,int y0,int x,int y){g.DrawLine(&p,a,y0,x,y);};
    Action kind=b.action==ToolMenu?(tool==Outline?Action::Region:tool):b.action;
    switch(kind){
    case Ink0:case Ink1:case Ink2:case Ink3:case Ink4:case SavePng:case ToolMenu:break;
    case MoreMenu:for(int x:{2,8,14})g.FillEllipse(&solid,x,8,3,3);break;
    case TextBold:case TextSize:case TextBg:
    case RatioFree:case Ratio169:case Ratio11:case Ratio43:case Ratio34:case Ratio916:break;
    case TextFont:
    case TextTool:line(2,3,16,3);line(9,3,9,16);line(6,16,12,16);break;
    case EffectsTool:for(int i=0;i<3;i++){line(2,4+i*5,16,4+i*5);g.FillEllipse(&solid,3+(i*5)%10,2+i*5,4,4);}break;
    case Action::Region:line(9,1,9,17);line(1,9,17,9);line(6,4,9,1);line(9,1,12,4);line(6,14,9,17);line(9,17,12,14);line(4,6,1,9);line(1,9,4,12);line(14,6,17,9);line(17,9,14,12);break;
    case Action::Pen:case MosaicBrush:{
        Point tip[]={{5,10},{13,2},{16,2},{15,5},{8,12}};g.DrawPolygon(&p,tip,5);g.FillEllipse(&solid,2,11,6,5);
        if(kind==MosaicBrush){g.FillRectangle(&solid,10,14,2,2);g.FillRectangle(&solid,14,11,2,2);}break;}
    case Highlighter:{
        Point body[]={{4,11},{11,3},{15,6},{8,14}};g.DrawPolygon(&p,body,4);
        SolidBrush bar(Color(150,c.GetR(),c.GetG(),c.GetB()));g.FillRectangle(&bar,2,14,14,3);break;}
    case Outline:g.DrawRectangle(&p,2,3,14,12);break;
    case EllipseTool:g.DrawEllipse(&p,2,3,14,12);break;
    case StepTool:g.DrawEllipse(&p,2,2,14,14);line(9,5,9,13);line(7,7,9,5);line(7,13,11,13);break;
    case Arrow:line(2,15,15,2);line(15,2,8,2);line(15,2,15,9);break;
    case Mosaic:for(int j=0;j<3;j++)for(int i=0;i<3;i++){SolidBrush tile(Color(BYTE(100+((i+j)%3)*70),c.GetR(),c.GetG(),c.GetB()));g.FillRectangle(&tile,1+i*6,1+j*6,5,5);}break;
    case TextColor:case StyleColor:{auto color=b.action==TextColor?activeTextColor():styles[hasStyle(tool)?tool:Action::Region].color;SolidBrush swatch(Color(255,GetRValue(color),GetGValue(color),GetBValue(color)));g.FillEllipse(&swatch,2,2,14,14);g.DrawEllipse(&p,2,2,14,14);break;}
    case Width:line(2,4,16,4);g.FillRectangle(&solid,2,8,14,2);g.FillRectangle(&solid,2,13,14,4);break;
    case FullScreen:line(2,6,2,2);line(2,2,6,2);line(12,2,16,2);line(16,2,16,6);line(2,12,2,16);line(2,16,6,16);line(12,16,16,16);line(16,16,16,12);break;
    case Ratio:g.DrawRectangle(&p,1,4,16,10);break;
    case PickColor:line(11,3,15,7);line(4,14,12,6);line(2,16,6,12);break;
    case Copy:g.DrawRectangle(&p,6,6,10,10);line(3,12,2,12);line(2,12,2,2);line(2,2,12,2);break;
    case Save:case SaveAs:case SaveJpg:line(9,1,9,12);line(5,8,9,12);line(9,12,13,8);line(2,12,2,16);line(2,16,16,16);line(16,16,16,12);break;
    case Undo:line(2,8,7,3);line(2,8,7,12);g.DrawBezier(&p,3,8,10,6,16,7,16,15);break;
    case Redo:line(16,8,11,3);line(16,8,11,12);g.DrawBezier(&p,15,8,8,6,2,7,2,15);break;
    case Cancel:line(3,3,15,15);line(15,3,3,15);break;
    case LastArea:g.DrawRectangle(&p,2,3,14,12);line(9,6,9,9);line(9,9,12,11);break;
    case NewArea:break;
    }
}
size_t resizableIndex(){
    if(textEdit)return SIZE_MAX;
    auto i=tool==TextTool?selectedText:selectedMark;
    if(i>=marks.size())return SIZE_MAX;
    auto kind=marks[i].tool;
    return (tool==Region||tool==kind)&&(kind==Outline||kind==EllipseTool||kind==Mosaic||kind==TextTool)&&marks[i].path.size()==2?i:SIZE_MAX;
}
constexpr int handleMasks[]={5,6,9,10,1,2,4,8};
RECT objectGrip(RECT r,int mask){
    int x=mask&1?r.left:mask&2?r.right-1:(r.left+r.right)/2;
    int y=mask&4?r.top:mask&8?r.bottom-1:(r.top+r.bottom)/2;
    int g=std::max(3,scale(4));return {x-g,y-g,x+g+1,y+g+1};
}
int gripAt(POINT p){
    auto i=resizableIndex();if(i==SIZE_MAX)return 0;
    for(int mask:handleMasks){auto r=objectGrip(markBounds(marks[i]),mask);if(PtInRect(&r,p))return mask;}return 0;
}
int objectMask=0;
int hitCropResize(POINT pt){
    if(tool!=Region||!box.w||!box.h||textEdit||(GetKeyState(VK_MENU)&0x8000))return 0;
    int g=std::max(5,scale(5));
    int l=box.x,r=box.x+box.w,t=box.y,b=box.y+box.h;
    if(pt.x<l-g||pt.x>r+g||pt.y<t-g||pt.y>b+g)return 0;
    int ix=std::min(g,std::max(2,box.w/4)),iy=std::min(g,std::max(2,box.h/4));
    bool nearL=(pt.x>=l-g&&pt.x<=l+ix),nearR=(pt.x>=r-ix&&pt.x<=r+g);
    bool nearT=(pt.y>=t-g&&pt.y<=t+iy),nearB=(pt.y>=b-iy&&pt.y<=b+g);
    int mask=(nearL?1:nearR?2:0)|(nearT?4:nearB?8:0);
    if(!mask)return 0;
    bool corner=(mask&3)&&(mask&12);
    RECT crop=rectOf(box);
    if(!corner&&PtInRect(&crop,pt)){
        for(size_t n=marks.size();n>0;n--)if(hits(marks[n-1],pt,true))return 0;
    }
    return mask;
}
constexpr int loupeCells=11;
bool loupeVisible(POINT pt){
    if(!overlay||textEdit||original.empty())return false;
    bool active=gesture==Gesture::Select||gesture==Gesture::ResizeCrop||(!box.w&&gesture==Gesture::Idle);
    if(!active||pt.x<0||pt.y<0||pt.x>=screenW||pt.y>=screenH)return false;
    if(gesture==Gesture::Idle){for(const auto& b:buttons)if(PtInRect(&b.area,pt))return false;}
    return true;
}
RECT loupeCard(POINT pt,RECT mon){
    int cell=std::max(6,scale(7)),grid=loupeCells*cell,infoH=scale(38),pad=scale(6);
    int w=grid+2*pad,h=grid+infoH+2*pad;
    int x=pt.x+scale(22),y=pt.y+scale(22);
    if(x+w>mon.right-scale(6))x=pt.x-w-scale(22);
    if(y+h>mon.bottom-scale(6))y=pt.y-h-scale(22);
    x=std::clamp<int>(x,mon.left+scale(4),std::max<int>(mon.left+scale(4),mon.right-w-scale(4)));
    y=std::clamp<int>(y,mon.top+scale(4),std::max<int>(mon.top+scale(4),mon.bottom-h-scale(4)));
    RECT card{x,y,x+w,y+h},clash{};
    if(!buttons.empty()&&IntersectRect(&clash,&card,&barBounds)){
        int altX=pt.x-w-scale(22);
        if(altX>=mon.left+scale(4))card={altX,y,altX+w,y+h};
    }
    return card;
}
void paintLoupe(HDC dc,POINT pt,RECT mon){
    if(!loupeVisible(pt))return;
    constexpr int cells=loupeCells,half=cells/2;
    int cell=std::max(6,scale(7)),grid=cells*cell,pad=scale(6);
    RECT card=loupeCard(pt,mon);
    {RECT mark=card;InflateRect(&mark,3,3);if(paintRegion&&RectInRegion(paintRegion,&mark))paintedLoupe=mark;}
    rounded(dc,card,RGB(20,28,35),scale(8));
    DWORD sample[cells*cells]{};
    const auto* src=reinterpret_cast<const DWORD*>(original.data());
    for(int j=0;j<cells;j++)for(int i=0;i<cells;i++){
        int sx=std::clamp<int>(pt.x+i-half,0,screenW-1),sy=std::clamp<int>(pt.y+j-half,0,screenH-1);
        sample[j*cells+i]=src[size_t(sy)*screenW+sx];
    }
    auto bi=bitmapInfo(cells,cells);
    int gx=card.left+pad,gy=card.top+pad;
    SetStretchBltMode(dc,COLORONCOLOR);
    StretchDIBits(dc,gx,gy,grid,grid,0,0,cells,cells,sample,&bi,DIB_RGB_COLORS,SRCCOPY);
    RECT border{gx-1,gy-1,gx+grid+1,gy+grid+1};FrameRect(dc,&border,(HBRUSH)GetStockObject(GRAY_BRUSH));
    RECT center{gx+half*cell,gy+half*cell,gx+(half+1)*cell,gy+(half+1)*cell};
    FrameRect(dc,&center,(HBRUSH)GetStockObject(WHITE_BRUSH));
    DWORD mid=sample[half*cells+half];
    unsigned r=(mid>>16)&255,g=(mid>>8)&255,b=mid&255;
    wchar_t line1[48],line2[32];
    swprintf_s(line1,L"%d, %d",int(pt.x),int(pt.y));
    swprintf_s(line2,L"#%02X%02X%02X",r,g,b);
    RECT swatch{gx,gy+grid+scale(6),gx+scale(14),gy+grid+scale(20)};
    rounded(dc,swatch,RGB(r,g,b),scale(3));
    FrameRect(dc,&swatch,(HBRUSH)GetStockObject(GRAY_BRUSH));
    SetTextColor(dc,RGB(238,242,245));
    RECT t1{gx+scale(19),gy+grid+scale(4),card.right-pad,gy+grid+scale(20)};
    DrawTextW(dc,line2,-1,&t1,DT_LEFT|DT_VCENTER|DT_SINGLELINE);
    SetTextColor(dc,RGB(168,182,194));
    RECT t2{gx,gy+grid+scale(20),card.right-pad,card.bottom-scale(2)};
    DrawTextW(dc,line1,-1,&t2,DT_LEFT|DT_VCENTER|DT_SINGLELINE);
}
std::wstring badgeLabel(){
    if(!(box.w&&box.h))return L"Выделите область мышью";
    std::wstring label=std::to_wstring(outSize(box.w,fx.zoom))+L" × "+std::to_wstring(outSize(box.h,fx.zoom));
    if(prefs.ratio>0&&prefs.ratio<std::size(ratioNames))label+=L" · "+std::wstring(ratioNames[prefs.ratio]);
    if(fx.zoom!=100)label+=L" · "+std::to_wstring(fx.zoom)+L"%";
    if(!fxName.empty()&&fxName!=neutralName)label+=L" · "+fxName;
    return label;
}
RECT badgeRect(HDC dc,const std::wstring& label,RECT mon){
    auto old=SelectObject(dc,editorFont?static_cast<HGDIOBJ>(editorFont):GetStockObject(DEFAULT_GUI_FONT));
    SIZE sz{};GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&sz);
    SelectObject(dc,old);
    int bw=sz.cx+16,bh=scale(24);
    auto placeBadge=[&](int px,int py)->RECT{
        int cx=std::clamp<int>(px,mon.left,std::max<int>(mon.left,mon.right-bw));
        int cy=std::clamp<int>(py,mon.top,std::max<int>(mon.top,mon.bottom-bh));
        return {cx,cy,cx+bw,cy+bh};
    };
    std::array<POINT,5> candidates={{
        {box.w?box.x:int(mon.left+12),box.w?box.y-scale(30):int(mon.top+scale(55))},
        {box.x+box.w-bw,box.y-scale(30)},
        {box.x+box.w-bw,box.y+box.h+scale(8)},
        {box.x,box.y+box.h+scale(8)},
        {box.x+box.w-bw-scale(6),box.y+scale(6)}
    }};
    size_t count=box.w?candidates.size():1;
    for(size_t i=0;i<count;i++){
        RECT badge=placeBadge(candidates[i].x,candidates[i].y),intersect{};
        bool overlaps=!buttons.empty()&&IntersectRect(&intersect,&barBounds,&badge);
        if(!overlaps)return badge;
    }
    return {};
}
RECT markDirty(const Mark& m){
    RECT r=markBounds(m);int pad=4*m.style.width+24+int(r.bottom-r.top)/4;
    InflateRect(&r,pad,pad);return r;
}
void paintEditor(HWND w){
    // Repaint only what changed: the update region drives every blit and every GDI+ draw below.
    HRGN update=CreateRectRgn(0,0,0,0);
    int updateKind=GetUpdateRgn(w,update,FALSE);
    PAINTSTRUCT ps;HDC windowDC=BeginPaint(w,&ps);
    HDC dc=frameDC;
    if(updateKind==ERROR||updateKind==NULLREGION){DeleteObject(update);update=CreateRectRgnIndirect(&ps.rcPaint);}
    SelectClipRgn(dc,update);paintRegion=update;
    auto touched=[&](RECT r){return !IsRectEmpty(&r)&&RectInRegion(update,&r);};
    if(touched(paintedLoupe))paintedLoupe={};
    if(touched(paintedBadge))paintedBadge={};
    if(touched(paintedMark))paintedMark={};
    auto rc=ps.rcPaint;
    BitBlt(dc,rc.left,rc.top,rc.right-rc.left,rc.bottom-rc.top,shadedDC,rc.left,rc.top,SRCCOPY);
    auto old=SelectObject(dc,editorFont?static_cast<HGDIOBJ>(editorFont):GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc,TRANSPARENT);
    int gripHalf=std::max(3,scale(3));
    if(box.w&&box.h){
        BitBlt(dc,box.x,box.y,box.w,box.h,frozenDC,box.x,box.y,SRCCOPY);
        for(const auto& m:marks)if(m.tool==TextTool&&(!textEdit||size_t(&m-marks.data())!=editingIndex)){
            int st=SaveDC(dc);IntersectClipRect(dc,box.x,box.y,box.x+box.w,box.y+box.h);
            drawTextMark(dc,m,{0,0,screenW,screenH},screenW,screenH);
            size_t idx=size_t(&m-marks.data());
            if((tool==TextTool&&idx==selectedText)||(tool==Region&&idx==selectedMark)){
                auto r=markBounds(m);FrameRect(dc,&r,(HBRUSH)GetStockObject(GRAY_BRUSH));
            }
            RestoreDC(dc,st);
        }
        if(tool==Region&&selectedMark<marks.size()&&marks[selectedMark].tool!=TextTool){
            int st=SaveDC(dc);IntersectClipRect(dc,box.x,box.y,box.x+box.w,box.y+box.h);
            auto mr=markBounds(marks[selectedMark]);InflateRect(&mr,3,3);
            FrameRect(dc,&mr,(HBRUSH)GetStockObject(WHITE_BRUSH));InflateRect(&mr,1,1);
            FrameRect(dc,&mr,(HBRUSH)GetStockObject(DKGRAY_BRUSH));
            RestoreDC(dc,st);
        }
        if(auto i=resizableIndex();i!=SIZE_MAX){
            auto bounds=markBounds(marks[i]);for(int mask:handleMasks){auto r=objectGrip(bounds,mask);
                FillRect(dc,&r,(HBRUSH)GetStockObject(WHITE_BRUSH));FrameRect(dc,&r,(HBRUSH)GetStockObject(BLACK_BRUSH));}
        }
        if(textEdit)paintDraft(dc);
        if(gesture==Gesture::Draw){drawMark(dc,pending);RECT d=markDirty(pending);if(touched(d))paintedMark=d;}
        else if((gesture==Gesture::MoveMark||gesture==Gesture::ResizeText)&&movingIndex<marks.size()){
            RECT d=markDirty(marks[movingIndex]);if(touched(d))paintedMark=d;
        }
        auto r=rectOf(box);auto s=styles[Region];SetDCBrushColor(dc,s.color);
        int border=std::min({s.width,box.w/2+1,box.h/2+1});
        for(int i=0;i<border;i++){FrameRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));InflateRect(&r,-1,-1);}
        if(tool==Region&&gesture==Gesture::Idle&&box.w>=scale(20)&&box.h>=scale(20)){
            SetDCBrushColor(dc,s.color);
            int l=box.x,rt=box.x+box.w,t=box.y,bm=box.y+box.h,mx=(l+rt)/2,my=(t+bm)/2;
            for(POINT kp:std::array<POINT,8>{{{l,t},{mx,t},{rt,t},{l,my},{rt,my},{l,bm},{mx,bm},{rt,bm}}}){
                RECT hr{kp.x-gripHalf,kp.y-gripHalf,kp.x+gripHalf+1,kp.y+gripHalf+1};
                FillRect(dc,&hr,(HBRUSH)GetStockObject(DC_BRUSH));
            }
        }
    }
    layoutButtons(dc);
    POINT pointer{};
    if(hoverValid)pointer=hoverPt;else{GetCursorPos(&pointer);ScreenToClient(w,&pointer);}
    if(!buttons.empty())rounded(dc,barBounds,RGB(30,39,47),scale(10));
    if(!IsRectEmpty(&ratioGroup))rounded(dc,ratioGroup,RGB(21,28,34),scale(8));
    for(const auto& b:buttons){
        if(isInk(b.action)){
            auto c=inks[int(b.action)-int(Ink0)];RECT outer=b.area;InflateRect(&outer,-scale(2),-scale(6));
            auto current=tool==TextTool?activeTextColor():styles[tool].color;
            if(current==c)rounded(dc,outer,RGB(81,232,206),scale(6));
            RECT inner=outer;InflateRect(&inner,-2,-2);rounded(dc,inner,c,scale(4));continue;
        }
        bool chip=isRatioAction(b.action);
        bool active=chip?(int(prefs.ratio)==int(b.action)-int(RatioFree))
            :((b.action==ToolMenu&&tool!=Region&&tool!=Outline)||(b.action==Outline&&tool==Outline)||(b.action==TextBold&&activeFont().lfWeight>=FW_BOLD)||(b.action==TextBg&&activeTextBg()!=0));
        bool hover=PtInRect(&b.area,pointer)!=0;
        if(chip){
            if(active)rounded(dc,b.area,RGB(20,138,124),scale(6));
            else if(hover)rounded(dc,b.area,RGB(52,66,76),scale(6));
        }else if(b.action==Copy||hover||active)
            rounded(dc,b.area,b.action==Copy?RGB(18,107,99):RGB(52,66,76),scale(7));
        COLORREF fg=chip?(active?RGB(255,255,255):RGB(206,216,222)):(active?RGB(153,240,218):RGB(242,245,246));
        if(!plainButton(b.action))icon(dc,b,fg);
        auto text=b.area;bool plain=plainButton(b.action);text.left+=plain?0:scale(31);SetTextColor(dc,fg);
        DrawTextW(dc,b.text.c_str(),-1,&text,(plain?DT_CENTER:DT_LEFT)|DT_VCENTER|DT_SINGLELINE);
    }
    RECT mon=activeMonitor();
    auto label=badgeLabel();
    RECT badge=badgeRect(dc,label,mon);
    if(!IsRectEmpty(&badge)){
        RECT mark=badge;InflateRect(&mark,2,2);if(touched(mark))paintedBadge=mark;
        rounded(dc,badge,RGB(20,32,40),scale(8));SetTextColor(dc,RGB(255,255,255));
        DrawTextW(dc,label.c_str(),-1,&badge,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    }
    paintLoupe(dc,pointer,mon);
    SelectObject(dc,old);
    paintedBox=box;
    SelectClipRgn(dc,nullptr);paintRegion=nullptr;
    BitBlt(windowDC,rc.left,rc.top,rc.right-rc.left,rc.bottom-rc.top,dc,rc.left,rc.top,SRCCOPY);
    DeleteObject(update);
    EndPaint(w,&ps);
}
void addDirty(HRGN acc,RECT r){
    if(r.right<=r.left||r.bottom<=r.top)return;
    HRGN t=CreateRectRgnIndirect(&r);CombineRgn(acc,acc,t,RGN_OR);DeleteObject(t);
}
RECT paddedRect(RECT r,int n){InflateRect(&r,n,n);return r;}
RECT boxRect(Box b,int pad){return (b.w>0&&b.h>0)?paddedRect(rectOf(b),pad):RECT{};}
void addFrame(HRGN acc,Box b,int m){
    if(b.w<=0||b.h<=0)return;
    RECT o=paddedRect(rectOf(b),m);
    addDirty(acc,{o.left,o.top,o.right,o.top+2*m});
    addDirty(acc,{o.left,o.bottom-2*m,o.right,o.bottom});
    addDirty(acc,{o.left,o.top,o.left+2*m,o.bottom});
    addDirty(acc,{o.right-2*m,o.top,o.right,o.bottom});
}
// Mouse moves repaint only the loupe, the badge, and the strips of the selection that actually changed.
void invalidateMove(HWND w,bool barChanged){
    HRGN rgn=CreateRectRgn(0,0,0,0);
    RECT mon=activeMonitor();
    int m=std::max(scale(10),styles[Region].width+std::max(3,scale(3))+scale(4));
    addDirty(rgn,paintedLoupe);
    addDirty(rgn,rebuiltDirty);rebuiltDirty={};
    if(loupeVisible(hoverPt))addDirty(rgn,paddedRect(loupeCard(hoverPt,mon),3));
    if(barChanged&&!buttons.empty())addDirty(rgn,barBounds);
    if(dragging){
        if(gesture==Gesture::Select||gesture==Gesture::ResizeCrop||gesture==Gesture::MoveCrop){
            {
                RECT ro=rectOf(paintedBox),rn=rectOf(box);
                HRGN a=CreateRectRgnIndirect(&ro),b=CreateRectRgnIndirect(&rn);
                CombineRgn(a,a,b,RGN_XOR);CombineRgn(rgn,rgn,a,RGN_OR);
                DeleteObject(a);DeleteObject(b);
                addFrame(rgn,paintedBox,m);addFrame(rgn,box,m);
            }
            addDirty(rgn,paintedBadge);
            RECT nb=badgeRect(frameDC,badgeLabel(),mon);
            addDirty(rgn,paddedRect(nb,2));
        }else{
            addDirty(rgn,paintedMark);
            if(gesture==Gesture::Draw)addDirty(rgn,markDirty(pending));
            else if((gesture==Gesture::MoveMark||gesture==Gesture::ResizeText)&&movingIndex<marks.size())addDirty(rgn,markDirty(marks[movingIndex]));
            else addDirty(rgn,boxRect(box,2));
        }
    }
    InvalidateRgn(w,rgn,FALSE);DeleteObject(rgn);
}
// WM_PAINT has the lowest priority: while the mouse keeps moving it can wait for a long time and a
// drag then refreshes in jumps. During a drag the window is painted at once, at most every 6 ms.
void paintSoon(HWND w){
    static LARGE_INTEGER frequency{},last{};
    if(!frequency.QuadPart)QueryPerformanceFrequency(&frequency);
    LARGE_INTEGER now{};QueryPerformanceCounter(&now);
    if(last.QuadPart&&now.QuadPart>=last.QuadPart&&(now.QuadPart-last.QuadPart)*1000<frequency.QuadPart*6)return;
    last=now;UpdateWindow(w);
}
void applyRatio(int i){
    prefs.ratio=i;
    if(box.w&&box.h){
        // Fit the proportion inside the area that was dragged (or the full screen), centred.
        Box extent=selection(anchor.x,anchor.y,cropEnd.x,cropEnd.y,screenW,screenH,0);
        Box fitted=selection(anchor.x,anchor.y,cropEnd.x,cropEnd.y,screenW,screenH,i);
        if(i>0&&fitted.w>0&&fitted.h>0&&extent.w>=fitted.w&&extent.h>=fitted.h){
            fitted.x=extent.x+(extent.w-fitted.w)/2;fitted.y=extent.y+(extent.h-fitted.h)/2;
        }
        if(fitted.w>0&&fitted.h>0)box=fitted;
    }
    LONG err=savePrefs(prefs);if(err!=ERROR_SUCCESS)systemError(L"Не удалось запомнить пропорции",err);
}
void selectFullMonitor(){
    RECT mon=activeMonitor();
    int mw=mon.right-mon.left,mh=mon.bottom-mon.top;
    if(mw<=0||mh<=0)return;
    if(prefs.ratio>0&&prefs.ratio<ratios.size()){
        Box fitted=selection(mon.left,mon.top,mon.right,mon.bottom,screenW,screenH,int(prefs.ratio));
        fitted.x=mon.left+(mw-fitted.w)/2;fitted.y=mon.top+(mh-fitted.h)/2;
        box=fitted;
    }else box={mon.left,mon.top,mw,mh};
    anchor={box.x,box.y};cropEnd={box.x+box.w,box.y+box.h};
    rebuild();
}
void adjustToolWidth(int dir){
    if(!hasStyle(tool))return;
    int cur=styles[tool].width,idx=0,n=int(std::size(sizes));
    for(int i=0;i<n;i++)if(sizes[i]<=cur)idx=i;
    int nextIdx=std::clamp(idx+dir,0,n-1);
    if(sizes[nextIdx]==cur&&dir>0&&idx+1<n)nextIdx=idx+1;
    if(sizes[nextIdx]!=cur){styles[tool].width=sizes[nextIdx];storeStyles();}
}
HMENU editorMenu(Action group){
    HMENU m=CreatePopupMenu();if(!m)return nullptr;
    auto add=[&](Action a,const std::wstring& label,UINT flags=0){AppendMenuW(m,MF_STRING|flags,UINT(a)+1,label.c_str());};
    if(group==ToolMenu){
        const std::pair<Action,const wchar_t*> items[]={
            {Region,L"Переместить\tV"},{Pen,L"Кисть\tB"},{Highlighter,L"Маркер\tH"},
            {Outline,L"Рамка\tU"},{EllipseTool,L"Эллипс\tO"},{Arrow,L"Стрелка\tA"},
            {StepTool,L"Шаг (1, 2, 3)\tN"},{TextTool,L"Текст\tT"},
            {Mosaic,L"Мозаика\tX"},{MosaicBrush,L"Мозаика-кисть"}
        };
        for(auto [a,label]:items)add(a,label,a==tool?MF_CHECKED:0);
        if(hasStyle(tool)){
            AppendMenuW(m,MF_SEPARATOR,0,nullptr);
            add(StyleColor,L"Цвет…");
            add(Width,L"Толщина: "+std::to_wstring(styles[tool].width)+L" px\t[ / ]");
        }
    }else{
        if(tool==TextTool)add(EffectsTool,L"Обработка кадра…\tE");
        add(Undo,L"Отменить изменение\tCtrl+Z",history.empty()?MF_GRAYED:0);
        add(Redo,L"Вернуть изменение\tCtrl+Y",redoStack.empty()?MF_GRAYED:0);
        add(FullScreen,L"Выделить весь экран\tF");
        add(LastArea,L"Последняя область\tR",lastAreaKnown?0:MF_GRAYED);
        add(NewArea,L"Выделить заново\tD",box.w&&box.h?0:MF_GRAYED);
        add(PickColor,L"Скопировать цвет пикселя\tK");
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        add(SaveAs,L"Сохранить как…\tCtrl+Shift+S");
        add(SavePng,L"Сохранить PNG без потерь");add(SaveJpg,L"Сохранить как JPG");
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        add(Cancel,L"Закрыть без сохранения\tEsc");
    }
    return m;
}
void command(HWND w,Action action){
    if(isInk(action)){setInk(inks[int(action)-int(Ink0)]);InvalidateRect(w,nullptr,FALSE);return;}
    if(action==TextFont||action==TextColor||action==TextSize||action==TextBold||action==TextBg){textStyle(w,action);return;}
    if(action!=ToolMenu&&action!=MoreMenu&&action!=Cancel&&textEdit)finishTyping(w,true);
    if(isRatioAction(action)){applyRatio(int(action)-int(RatioFree));rebuild();InvalidateRect(w,nullptr,FALSE);return;}

    if(action==ToolMenu||action==MoreMenu){
        auto m=editorMenu(action);if(!m)return;
        POINT p;GetCursorPos(&p);TPMPARAMS tp{};tp.cbSize=sizeof(tp);
        for(auto& b:buttons)if(b.action==action){tp.rcExclude=b.area;MapWindowPoints(w,nullptr,(POINT*)&tp.rcExclude,2);
            p={tp.rcExclude.left,tp.rcExclude.bottom};break;}
        int id=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_VERTICAL,p.x,p.y,w,&tp);
        DestroyMenu(m);if(id)command(w,Action(id-1));return;
    }
    if(action==Cancel){endCapture();return;}
    if(action==FullScreen){selectFullMonitor();InvalidateRect(w,nullptr,FALSE);return;}
    if(action==LastArea){if(restoreArea())InvalidateRect(w,nullptr,FALSE);return;}
    if(action==NewArea){
        // Drops the selection so that a new one can be drawn anywhere, even where the old one was.
        if(!dragging&&box.w&&box.h){box={};selectedMark=SIZE_MAX;selectedText=SIZE_MAX;rebuild();InvalidateRect(w,nullptr,FALSE);}
        return;
    }
    if(action==PickColor){
        POINT pt{};GetCursorPos(&pt);ScreenToClient(w,&pt);
        pt.x=std::clamp<LONG>(pt.x,0,std::max(0,screenW-1));pt.y=std::clamp<LONG>(pt.y,0,std::max(0,screenH-1));
        const DWORD* buf=pixels?reinterpret_cast<const DWORD*>(pixels):reinterpret_cast<const DWORD*>(original.data());
        if(buf){
            DWORD v=buf[size_t(pt.y)*screenW+pt.x];wchar_t hex[16];
            swprintf_s(hex,L"#%02X%02X%02X",(v>>16)&255,(v>>8)&255,v&255);
            if(copyText(hex))notifySuccess(std::wstring(L"Цвет скопирован: ")+hex);
        }
        return;
    }
    if(action==EffectsTool){editEffects(w);}else if(action==Ratio){
        HMENU menu=CreatePopupMenu();
        for(int i=0;i<ratioCount;i++)AppendMenuW(menu,MF_STRING|(prefs.ratio==DWORD(i)?MF_CHECKED:0),i+1,ratioNames[i]);
        POINT pt;GetCursorPos(&pt);
        int id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,0,w,nullptr);
        DestroyMenu(menu);if(id){applyRatio(id-1);rebuild();}
    }else if(action==Width){
        if(!hasStyle(tool))return;
        HMENU menu=CreatePopupMenu();
        for(int size:sizes)AppendMenuW(menu,MF_STRING|(size==styles[tool].width?MF_CHECKED:0),size,(std::to_wstring(size)+L" px").c_str());
        POINT pt;GetCursorPos(&pt);int size=TrackPopupMenu(menu,TPM_RETURNCMD,pt.x,pt.y,0,w,nullptr);DestroyMenu(menu);
        if(size){styles[tool].width=size;storeStyles();}
    }else if(action==StyleColor){
        if(!hasStyle(tool))return;
        bool choose=true;
        if(isMosaic(tool)){
            HMENU menu=CreatePopupMenu();AppendMenuW(menu,MF_STRING|(!styles[tool].tinted?MF_CHECKED:0),1,L"Исходные цвета");
            AppendMenuW(menu,MF_STRING,2,L"Выбрать оттенок…");POINT pt;GetCursorPos(&pt);
            int id=TrackPopupMenu(menu,TPM_RETURNCMD,pt.x,pt.y,0,w,nullptr);DestroyMenu(menu);
            if(id==1){styles[tool].tinted=FALSE;storeStyles();}choose=id==2;
        }
        if(choose){
            static COLORREF custom[16]{};CHOOSECOLORW picker{};picker.lStructSize=sizeof(picker);picker.hwndOwner=w;picker.lpCustColors=custom;
            picker.rgbResult=styles[tool].color;picker.Flags=CC_FULLOPEN|CC_RGBINIT;
            activePopup=w;bool picked=ChooseColorW(&picker)!=FALSE;activePopup=nullptr;
            if(picked)setInk(picker.rgbResult);
        }
    }else if(action==Undo){undoMark();selectedText=SIZE_MAX;selectedMark=SIZE_MAX;}
    else if(action==Redo){redoMark();selectedText=SIZE_MAX;selectedMark=SIZE_MAX;}
    else if(action==Copy||action==Save||action==SaveAs||action==SavePng||action==SaveJpg){
        if(!box.w||!box.h)return;
        GdiFlush();OutputImage img;if(!img.render())return;std::wstring result;
        if(action==Copy){
            if(!copyBox(img.s))return;
            result=L"Снимок скопирован в буфер обмена";
        }else if(action==SaveAs){
            auto path=saveBoxAs(w,img.s);if(path.empty())return;
            result=L"Сохранено в "+path.wstring();
        }else{
            auto path=saveBox(action==SavePng?0:action==SaveJpg?1:prefs.format,img.s);if(path.empty())return;
            result=L"Сохранено в "+path.wstring();
        }
        rememberArea();endCapture();notifySuccess(result);return;
    }else{
        tool=action;
        if(tool!=Region)selectedMark=SIZE_MAX;
    }
    InvalidateRect(w,nullptr,FALSE);
}
HCURSOR cursorForPoint(POINT p){
    if(!dragging){
        for(auto& b:buttons)if(PtInRect(&b.area,p))return LoadCursorW(nullptr,IDC_HAND);
    }
    int mask=dragging&&gesture==Gesture::ResizeCrop?cropResizeMask:hitCropResize(p);
    int obj=dragging&&gesture==Gesture::ResizeText?objectMask:gripAt(p);if(obj)mask=obj;
    if(mask==5||mask==10)return LoadCursorW(nullptr,IDC_SIZENWSE);
    if(mask==6||mask==9)return LoadCursorW(nullptr,IDC_SIZENESW);
    if(mask==1||mask==2)return LoadCursorW(nullptr,IDC_SIZEWE);
    if(mask==4||mask==8)return LoadCursorW(nullptr,IDC_SIZENS);
    auto crop=rectOf(box);
    if(PtInRect(&crop,p)){
        if(tool==TextTool){
            for(size_t n=marks.size();n>0;n--){
                const auto& m=marks[n-1];if(m.tool!=TextTool||!hits(m,p,true))continue;
                return LoadCursorW(nullptr,IDC_SIZEALL);
            }
            return LoadCursorW(nullptr,IDC_IBEAM);
        }
        if(tool==Region)return LoadCursorW(nullptr,IDC_SIZEALL);
        if(tool==Outline||tool==EllipseTool||tool==StepTool){
            for(size_t n=marks.size();n>0;n--)if(marks[n-1].tool==tool&&hits(marks[n-1],p,tool==StepTool))return LoadCursorW(nullptr,IDC_SIZEALL);
        }
    }
    return LoadCursorW(instance,MAKEINTRESOURCEW(3));
}
void beginDrag(POINT pt){
    dragStart=pt;previousCrop=box;auto crop=rectOf(box);
    objectMask=gripAt(pt);
    if(objectMask){movingIndex=resizableIndex();moveOriginal=marks[movingIndex];gesture=Gesture::ResizeText;return;}
    int rmask=hitCropResize(pt);
    if(rmask){
        cropResizeMask=rmask;gesture=Gesture::ResizeCrop;selectedMark=SIZE_MAX;selectedText=SIZE_MAX;return;
    }
    if(!PtInRect(&crop,pt)){
        gesture=Gesture::Select;anchor=pt;cropEnd=pt;monitorPoint=pt;ClientToScreen(overlay,&monitorPoint);box={};selectedText=SIZE_MAX;selectedMark=SIZE_MAX;return;
    }
    if(GetKeyState(VK_MENU)&0x8000){gesture=Gesture::MoveCrop;return;}
    if(tool==TextTool){
        for(size_t n=marks.size();n>0;n--){auto& m=marks[n-1];if(m.tool!=TextTool||!hits(m,pt,true))continue;
            selectedText=n-1;selectedMark=n-1;movingIndex=n-1;moveOriginal=m;
            gesture=Gesture::MoveMark;
            return;
        }
        startTyping(overlay,pt);
        return;
    }
    if(tool==Region||tool==Outline||tool==EllipseTool||tool==StepTool){
        for(size_t n=marks.size();n>0;n--){
            const auto& m=marks[n-1];
            if((tool==Region||m.tool==tool)&&hits(m,pt,tool==Region||tool==StepTool)){
                movingIndex=n-1;selectedMark=n-1;
                selectedText=(m.tool==TextTool)?(n-1):SIZE_MAX;
                moveOriginal=m;gesture=Gesture::MoveMark;return;
            }
        }
        if(tool==Region){selectedMark=SIZE_MAX;selectedText=SIZE_MAX;gesture=Gesture::MoveCrop;return;}
    }
    gesture=Gesture::Draw;
    pending={tool,box,styles[hasStyle(tool)?tool:Pen],{pt},{},{},tool==StepTool?nextStepNumber():0};
}
POINT constrainDrawPoint(Action kind,POINT start,POINT pt,Box bounds){
    if(kind==Arrow){
        double dx=pt.x-start.x,dy=pt.y-start.y,len=std::hypot(dx,dy);
        if(len<1.0)return pt;
        constexpr double step=3.14159265358979323846/4.0;
        double ang=std::round(std::atan2(dy,dx)/step)*step;
        double ux=std::cos(ang),uy=std::sin(ang),maxT=len;
        if(ux>1e-6)maxT=std::min(maxT,(bounds.x+bounds.w-1-start.x)/ux);
        else if(ux<-1e-6)maxT=std::min(maxT,(bounds.x-start.x)/ux);
        if(uy>1e-6)maxT=std::min(maxT,(bounds.y+bounds.h-1-start.y)/uy);
        else if(uy<-1e-6)maxT=std::min(maxT,(bounds.y-start.y)/uy);
        maxT=std::max(0.0,maxT);
        return {LONG(std::lround(start.x+ux*maxT)),LONG(std::lround(start.y+uy*maxT))};
    }
    if(kind==Outline||kind==EllipseTool||kind==Mosaic){
        int dx=pt.x-start.x,dy=pt.y-start.y;
        int sx=dx<0?-1:1,sy=dy<0?-1:1;
        int maxX=sx>0?(bounds.x+bounds.w-1-start.x):(start.x-bounds.x);
        int maxY=sy>0?(bounds.y+bounds.h-1-start.y):(start.y-bounds.y);
        int side=std::min({std::abs(dx),std::abs(dy),maxX,maxY});
        return {start.x+sx*side,start.y+sy*side};
    }
    return pt;
}
std::pair<int,int> clampMarkDelta(RECT r,int dx,int dy){
    int a=box.x-r.left,b=box.x+box.w-r.right;
    int c=box.y-r.top,d=box.y+box.h-r.bottom;
    return {std::clamp(dx,std::min({0,a,b}),std::max({0,a,b})),std::clamp(dy,std::min({0,c,d}),std::max({0,c,d}))};
}
// A mark was changed in place: refresh the frozen image where it was and where it is now.
void rebuildMoved(RECT before,const Mark& m){
    RECT after=markReach(m),both{};UnionRect(&both,&before,&after);rebuildArea(both);
}
void trackPoint(POINT pt){
    int dx=pt.x-dragStart.x,dy=pt.y-dragStart.y;
    bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
    int ratioMode=prefs.ratio?int(prefs.ratio):(shift?2:0);
    if(gesture==Gesture::MoveCrop){
        box.x=std::clamp(previousCrop.x+dx,0,screenW-box.w);
        box.y=std::clamp(previousCrop.y+dy,0,screenH-box.h);
    }else if(gesture==Gesture::ResizeCrop){
        box=resizeBox(previousCrop,cropResizeMask,dx,dy,screenW,screenH,ratioMode);
    }else if(gesture==Gesture::ResizeText){
        auto r=markBounds(moveOriginal);auto& m=marks[movingIndex];
        Box start{int(r.left),int(r.top),int(r.right-r.left),int(r.bottom-r.top)};
        // Text corners scale proportionally; side grips stretch one axis. Cropping ratio is unrelated.
        if((objectMask&3)&&(objectMask&12)&&m.tool==TextTool){
            int dw=dx*(objectMask&1?-1:1),dh=dy*(objectMask&4?-1:1);
            double f=std::abs(dw)*double(start.h)>=std::abs(dh)*double(start.w)?double(start.w+dw)/start.w:double(start.h+dh)/start.h;
            int limW=objectMask&1?r.right-box.x:box.x+box.w-r.left,limH=objectMask&4?r.bottom-box.y:box.y+box.h-r.top;
            f=std::max(0.,std::min({f,double(limW)/start.w,double(limH)/start.h}));
            dx=(std::max(1,int(std::lround(start.w*f)))-start.w)*(objectMask&1?-1:1);
            dy=(std::max(1,int(std::lround(start.h*f)))-start.h)*(objectMask&4?-1:1);
        }
        int l=r.left,t=r.top,rr=r.right,bb=r.bottom;
        if(objectMask&1)l=std::min(rr-1,std::max(box.x,l+dx));
        if(objectMask&2)rr=std::max(l+1,std::min(box.x+box.w,rr+dx));
        if(objectMask&4)t=std::min(bb-1,std::max(box.y,t+dy));
        if(objectMask&8)bb=std::max(t+1,std::min(box.y+box.h,bb+dy));
        if(m.path.front().x==l&&m.path.front().y==t&&m.path.back().x==rr-1&&m.path.back().y==bb-1)return;
        RECT before=markReach(m);
        m.path={{l,t},{rr-1,bb-1}};m.clip=box;
        if(m.tool!=TextTool)rebuildMoved(before,m);
    }else if(gesture==Gesture::MoveMark){
        auto [cdx,cdy]=clampMarkDelta(markBounds(moveOriginal),dx,dy);
        auto& m=marks[movingIndex];if(m.path.front().x==moveOriginal.path.front().x+cdx&&m.path.front().y==moveOriginal.path.front().y+cdy)return;
        RECT before=markReach(m);
        m=moveOriginal;m.clip.x+=cdx;m.clip.y+=cdy;
        for(auto& p:m.path){p.x+=cdx;p.y+=cdy;}
        if(m.tool!=TextTool)rebuildMoved(before,m);
    }else if(gesture==Gesture::Select){
        cropEnd=pt;box=selection(anchor.x,anchor.y,pt.x,pt.y,screenW,screenH,ratioMode);
    }else if(gesture==Gesture::Draw){
        pt.x=std::clamp<LONG>(pt.x,box.x,box.x+box.w-1);pt.y=std::clamp<LONG>(pt.y,box.y,box.y+box.h-1);
        if(tool==StepTool){pending.path[0]=pt;return;}
        if(shift&&!freehand(tool))pt=constrainDrawPoint(tool,pending.path.front(),pt,box);
        if(!freehand(tool)&&pending.path.size()>1)pending.path.back()=pt;
        else if(pt.x!=pending.path.back().x||pt.y!=pending.path.back().y)pending.path.push_back(pt);
    }
}
void finishDrag(bool accept){
    if(gesture==Gesture::Draw&&accept){
        bool valid=freehand(pending.tool)||pending.tool==StepTool||pending.path.size()>=2;
        if(valid){
            size_t idx=marks.size();
            pushChange(Op::Add,idx,{},pending);
            marks.push_back(std::move(pending));selectedMark=idx;selectedText=SIZE_MAX;
            drawMark(frozenDC,marks.back());
        }
    }else if(gesture==Gesture::ResizeText){
        if(accept){
            auto a=marks[movingIndex].path.back(),b=moveOriginal.path.back();
            if(a.x!=b.x||a.y!=b.y||marks[movingIndex].path.front().x!=moveOriginal.path.front().x||marks[movingIndex].path.front().y!=moveOriginal.path.front().y)pushChange(Op::Modify,movingIndex,moveOriginal,marks[movingIndex]);
        }else{marks[movingIndex]=moveOriginal;if(marks[movingIndex].tool!=TextTool)rebuild();}
    }else if(gesture==Gesture::MoveMark){
        auto p=marks[movingIndex].path.front(),q=moveOriginal.path.front();
        if(accept&&(p.x!=q.x||p.y!=q.y))pushChange(Op::Modify,movingIndex,std::move(moveOriginal),marks[movingIndex]);
        if(!accept){marks[movingIndex]=std::move(moveOriginal);rebuild();}
    }else if(gesture==Gesture::MoveCrop||gesture==Gesture::ResizeCrop||gesture==Gesture::Select){
        if(!accept)box=previousCrop;
        if(!fx.neutral())rebuild();
        if(gesture==Gesture::MoveCrop||gesture==Gesture::ResizeCrop||!accept){anchor={box.x,box.y};cropEnd={box.x+box.w,box.y+box.h};}
    }
    moveOriginal={};pending={};cropResizeMask=0;dragging=false;gesture=Gesture::Idle;
}
bool nudgeOrDeleteMark(HWND w,size_t idx,WPARAM wp){
    if(idx>=marks.size())return false;
    auto& m=marks[idx];
    if(wp==VK_DELETE||wp==VK_BACK){
        auto removed=m;
        marks.erase(marks.begin()+idx);
        pushChange(Op::Remove,idx,std::move(removed),{});
        selectedText=SIZE_MAX;selectedMark=SIZE_MAX;
        rebuild();InvalidateRect(w,nullptr,FALSE);return true;
    }
    if(wp==VK_ESCAPE){
        selectedText=SIZE_MAX;selectedMark=SIZE_MAX;
        InvalidateRect(w,nullptr,FALSE);return true;
    }
    if(wp>=VK_LEFT&&wp<=VK_DOWN){
        int step=(GetKeyState(VK_SHIFT)&0x8000)?10:1;
        int dx=(int(wp==VK_RIGHT)-int(wp==VK_LEFT))*step,dy=(int(wp==VK_DOWN)-int(wp==VK_UP))*step;
        auto [cdx,cdy]=clampMarkDelta(markBounds(m),dx,dy);
        if(cdx||cdy){
            auto prev=m;
            for(auto& p:m.path){p.x+=cdx;p.y+=cdy;}
            m.clip.x+=cdx;m.clip.y+=cdy;
            pushChange(Op::Modify,idx,std::move(prev),m);
            if(m.tool!=TextTool)rebuild();
        }
        InvalidateRect(w,nullptr,FALSE);return true;
    }
    return false;
}
LRESULT handleOverlay(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    switch(msg){
    case WM_SETCURSOR:{
        if(LOWORD(lp)!=HTCLIENT)break;
        POINT p;GetCursorPos(&p);ScreenToClient(w,&p);
        SetCursor(cursorForPoint(p));return TRUE;
    }
    case finishTextMsg:finishTyping(w,wp!=0);return 0;
    case WM_COMMAND:if(textEdit&&HWND(lp)==textEdit&&HIWORD(wp)==EN_CHANGE)placeTextInput();return 0;
    case WM_CTLCOLOREDIT:if(textEdit&&HWND(lp)==textEdit){
        auto c=draft.style.color;bool light=GetRValue(c)*30+GetGValue(c)*59+GetBValue(c)*11<12800;
        SetTextColor(HDC(wp),c);SetBkColor(HDC(wp),light?RGB(245,245,245):RGB(38,42,46));
        auto b=(HBRUSH)GetStockObject(DC_BRUSH);SetDCBrushColor(HDC(wp),light?RGB(245,245,245):RGB(38,42,46));return (LRESULT)b;
    }break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:paintEditor(w);return 0;
    case WM_CLOSE:case WM_RBUTTONDOWN:endCapture();return 0;
    case WM_KEYDOWN:{
        bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0,shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
        if(!dragging&&!textEdit&&!ctrl){
            size_t activeIdx=(tool==TextTool&&textSelected())?selectedText:((tool==Region&&selectedMark<marks.size())?selectedMark:SIZE_MAX);
            if(activeIdx<marks.size()&&nudgeOrDeleteMark(w,activeIdx,wp))return 0;
        }
        if(wp==VK_ESCAPE){endCapture();return 0;}
        if(dragging)return 0;
        if(ctrl){
            if(wp=='Z')command(w,shift?Redo:Undo);
            else if(wp=='Y')command(w,Redo);
            else if(wp=='C')command(w,Copy);
            else if(wp=='S')command(w,shift?SaveAs:Save);
            else if(wp=='A'&&!textEdit)command(w,FullScreen);
            else if(wp>=VK_LEFT&&wp<=VK_DOWN&&tool==Region&&box.w&&box.h){
                int step=shift?10:1;
                int dx=(int(wp==VK_RIGHT)-int(wp==VK_LEFT))*step,dy=(int(wp==VK_DOWN)-int(wp==VK_UP))*step;
                int mask=(dx!=0?2:0)|(dy!=0?8:0);
                box=resizeBox(box,mask,dx,dy,screenW,screenH,int(prefs.ratio));
                anchor={box.x,box.y};cropEnd={box.x+box.w,box.y+box.h};
                if(!fx.neutral())rebuild();
                InvalidateRect(w,nullptr,FALSE);
            }
            return 0;
        }
        if(tool==Region&&box.w&&box.h&&selectedMark==SIZE_MAX&&wp>=VK_LEFT&&wp<=VK_DOWN){
            int step=shift?10:1;
            box.x=std::clamp<int>(box.x+(int(wp==VK_RIGHT)-int(wp==VK_LEFT))*step,0,screenW-box.w);
            box.y=std::clamp<int>(box.y+(int(wp==VK_DOWN)-int(wp==VK_UP))*step,0,screenH-box.h);
            anchor={box.x,box.y};cropEnd={box.x+box.w,box.y+box.h};
            if(!fx.neutral())rebuild();
            InvalidateRect(w,nullptr,FALSE);return 0;
        }
        if(wp>='1'&&wp<WPARAM('1'+ratioCount)){applyRatio(int(wp-'1'));rebuild();InvalidateRect(w,nullptr,FALSE);}
        else if(wp=='F')command(w,FullScreen);
        else if(wp=='K')command(w,PickColor);
        else if(wp=='R'){restoreArea();InvalidateRect(w,nullptr,FALSE);}
        else if(wp=='D')command(w,NewArea);
        else if(wp==VK_RETURN)command(w,prefs.destination?Save:Copy);
        else if(wp==VK_OEM_4&&box.w){adjustToolWidth(-1);InvalidateRect(w,nullptr,FALSE);}
        else if(wp==VK_OEM_6&&box.w){adjustToolWidth(1);InvalidateRect(w,nullptr,FALSE);}
        else if(box.w){
            if(wp=='V'||wp=='M')command(w,Region);
            else if(wp=='B'||wp=='P')command(w,Pen);
            else if(wp=='H')command(w,Highlighter);
            else if(wp=='U')command(w,Outline);
            else if(wp=='O')command(w,EllipseTool);
            else if(wp=='A')command(w,Arrow);
            else if(wp=='N')command(w,StepTool);
            else if(wp=='X')command(w,Mosaic);
            else if(wp=='T')command(w,TextTool);
            else if(wp=='E')command(w,EffectsTool);
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        for(auto& b:buttons)if(PtInRect(&b.area,pt))return 0;
        if(textEdit){
            auto r=markBounds(draft);
            if(PtInRect(&r,pt)){selectWordAt(pt);return 0;}
            finishTyping(w,true);
        }
        for(size_t n=marks.size();n>0;n--){
            if(marks[n-1].tool==TextTool&&hits(marks[n-1],pt,true)){
                size_t idx=n-1;
                if(!history.empty()){
                    const auto& last=history.back();
                    if(last.op==Op::Add&&last.index==marks.size()-1&&last.index!=idx&&last.after.path.size()<=2&&
                       std::hypot(last.after.path.front().x-pt.x,last.after.path.front().y-pt.y)<=6.0){
                        undoMark();redoStack.clear();

                    }
                }
                tool=TextTool;selectedMark=idx;
                startTyping(w,marks[idx].path.front(),idx);
                if(textEdit)positionCaret(pt,false);
                return 0;
            }
        }
        [[fallthrough]];
    case WM_LBUTTONDOWN:
        if(dragging)return 0;
        for(const auto& b:buttons)if(PtInRect(&b.area,pt)){command(w,b.action==Outline&&tool==Outline?Region:b.action);return 0;} // a second click on the frame button returns to moving
        if(textEdit){
            auto r=markBounds(draft);InflateRect(&r,2,2);
            if(PtInRect(&r,pt)){positionCaret(pt,(GetKeyState(VK_SHIFT)&0x8000)!=0);dragSelecting=true;SetCapture(w);return 0;}
            finishTyping(w,true);
        }
        beginDrag(pt);if(gesture==Gesture::Idle){InvalidateRect(w,nullptr,FALSE);return 0;}dragging=true;SetCapture(w);InvalidateRect(w,nullptr,FALSE);return 0;
    case WM_MOUSEMOVE:
        if(hoverValid&&pt.x==hoverPt.x&&pt.y==hoverPt.y&&!dragSelecting)return 0;
        hoverPt=pt;hoverValid=true;
        if(dragSelecting&&textEdit){positionCaret(pt,true);return 0;}
        if(dragging){trackPoint(pt);invalidateMove(w,false);paintSoon(w);}
        else{
            int now=-1;for(auto& b:buttons)if(PtInRect(&b.area,pt))now=int(b.action);
            bool changed=now!=hoveredAction;hoveredAction=now;
            if(!box.w)invalidateMove(w,changed);
            else if(changed)InvalidateRect(w,&barBounds,FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if(dragSelecting){dragSelecting=false;ReleaseCapture();return 0;}
        if(dragging){trackPoint(pt);finishDrag(true);ReleaseCapture();InvalidateRect(w,nullptr,FALSE);}return 0;
    case WM_CAPTURECHANGED:dragSelecting=false;if(dragging){finishDrag(false);InvalidateRect(w,nullptr,FALSE);}return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}

LRESULT CALLBACK overlayProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    try{return handleOverlay(w,msg,wp,lp);}
    catch(const std::bad_alloc&){
        endCapture();alert(L"Недостаточно памяти для редактирования снимка.");return 0;
    }
}
