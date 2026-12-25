// Text stays editable and is composited last, at the destination resolution.
LOGFONTW defaultFont(){LOGFONTW f{};f.lfHeight=-28;f.lfWeight=FW_NORMAL;wcscpy_s(f.lfFaceName,L"Segoe UI");return f;}
LOGFONTW lastFont=defaultFont();
bool proportional=false;
Gdiplus::SizeF textExtent(const Mark& m){
    if(m.text.empty())return {};
    using namespace Gdiplus;Graphics g(frozenDC);Font f(frozenDC,&m.font);RectF b{};
    StringFormat fmt(StringFormat::GenericTypographic());setupTextFormat(fmt);
    auto measured=measurableText(m.text);
    if(f.GetLastStatus()!=Ok||g.MeasureString(measured.c_str(),-1,&f,PointF(0,0),&fmt,&b)!=Ok)return {};
    return {b.Width,b.Height};
}
struct OutputImage {
    Surface s{};HDC dc{};HBITMAP bm{};HGDIOBJ old{};
    ~OutputImage(){if(old)SelectObject(dc,old);if(bm)DeleteObject(bm);if(dc)DeleteDC(dc);}
    bool render(){
        GdiFlush();
        int bx=std::clamp(box.x,0,screenW),by=std::clamp(box.y,0,screenH);
        int bw=std::clamp(box.w,0,screenW-bx),bh=std::clamp(box.h,0,screenH-by);
        if(bw<=0||bh<=0)return false;
        s={pixels+(size_t(by)*screenW+bx)*4,bw,bh,screenW*4};
        bool text=std::any_of(marks.begin(),marks.end(),[](auto& m){return m.tool==TextTool;});
        if(!text&&fx.zoom==100)return true;
        int w=outSize(bw,fx.zoom),h=outSize(bh,fx.zoom);
        if(int64_t(w)*h>64*1024*1024){alert(L"Слишком большой результат. Уменьшите масштаб или область.");return false;}
        auto info=bitmapInfo(w,h);void* raw=nullptr;
        dc=CreateCompatibleDC(frozenDC);bm=CreateDIBSection(frozenDC,&info,DIB_RGB_COLORS,&raw,nullptr,0);
        if(!dc||!bm||!(old=SelectObject(dc,bm))){alert(L"Недостаточно памяти для экспорта.");return false;}
        if(fx.zoom==100||fx.nearest){
            SetStretchBltMode(dc,COLORONCOLOR);
            if(!StretchBlt(dc,0,0,w,h,frozenDC,bx,by,bw,bh,SRCCOPY)){systemError(L"Не удалось масштабировать снимок",GetLastError());return false;}
        }else{
            using namespace Gdiplus;
            Bitmap src(bw,bh,s.stride,PixelFormat32bppRGB,s.data);
            Graphics g(dc);g.SetInterpolationMode(InterpolationModeHighQualityBicubic);g.SetPixelOffsetMode(PixelOffsetModeHalf);
            ImageAttributes ia;ia.SetWrapMode(WrapModeTileFlipXY);
            if(g.DrawImage(&src,Rect(0,0,w,h),0,0,bw,bh,UnitPixel,&ia)!=Ok){alert(L"Ошибка масштабирования.");return false;}
        }
        for(const auto& m:marks)if(m.tool==TextTool)drawTextMark(dc,m,{bx,by,bw,bh},w,h);
        GdiFlush();s={(BYTE*)raw,w,h,w*4};return true;
    }
};
const std::wstring presetKey=std::wstring(settingsKey)+L"\\PresetsV1";
const wchar_t neutralName[]=L"Без обработки";
bool getPreset(const std::wstring& name,Effects& out){
    Effects e;DWORD n=sizeof(e);if(name==neutralName){out={};return true;}
    if(name.empty()||RegGetValueW(HKEY_CURRENT_USER,presetKey.c_str(),name.c_str(),RRF_RT_REG_BINARY,nullptr,&e,&n)||n!=sizeof(e)||!e.valid())return false;
    out=e;return true;
}
void loadDefault(){
    wchar_t name[81]{};DWORD size=sizeof name;fx={};fxName=neutralName;
    if(!RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"DefaultPreset",RRF_RT_REG_SZ,nullptr,name,&size)&&getPreset(name,fx))fxName=name;
}
void rememberArea(){
    Box b{originX+box.x,originY+box.y,box.w,box.h};
    RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"LastArea",REG_BINARY,&b,sizeof b);
}
// The last copied or saved area in overlay coordinates, if it still fits on the current screens.
bool lastArea(Box& area){
    Box b{};DWORD n=sizeof b;
    if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"LastArea",RRF_RT_REG_BINARY,nullptr,&b,&n)||n!=sizeof b)return false;
    auto x=int64_t(b.x)-originX,y=int64_t(b.y)-originY;
    if(x<0||y<0||b.w<=0||b.h<=0||x+b.w>screenW||y+b.h>screenH)return false;
    area={int(x),int(y),b.w,b.h};return true;
}
// Set when a capture starts: whether there is a last area to offer on the bar and in the menu.
bool lastAreaKnown=false;
bool restoreArea(){
    Box b{};if(!lastArea(b))return false;
    box=b;anchor={box.x,box.y};cropEnd={box.x+box.w,box.y+box.h};
    monitorPoint={originX+b.x+b.w/2,originY+b.y+b.h/2};rebuild();return true;
}
constexpr int Effects::*fields[]={&Effects::bright,&Effects::contrast,&Effects::sat,&Effects::sharp,&Effects::smooth,&Effects::grain,&Effects::quality};
struct FxEdit {
    Effects e;std::wstring name;HWND owner{};bool before=false,queued=false;
    void queue(HWND d){if(!queued)queued=SetTimer(d,1,16,nullptr)!=0;}
    void preview(){
        if(!pixels||!owner||!IsWindow(owner))return;
        auto next=before?Effects{}:e;
        bool repaint=fx.bright!=next.bright||fx.contrast!=next.contrast||fx.sat!=next.sat||
            fx.sharp!=next.sharp||fx.smooth!=next.smooth||fx.grain!=next.grain;
        fx=next;
        if(repaint)rebuild(true);
       InvalidateRect(owner,nullptr,FALSE);UpdateWindow(owner);
    }
    void refresh(HWND d){
        for(int i=0;i<7;i++)SetDlgItemInt(d,640+i,e.*fields[i],TRUE);
        queue(d);
    }
    void show(HWND d){
        for(int i=0;i<7;i++)SendDlgItemMessageW(d,610+i,TBM_SETPOS,TRUE,e.*fields[i]);
        SendDlgItemMessageW(d,620,CB_SETCURSEL,(e.zoom-100)/50,0);
        CheckDlgButton(d,621,e.nearest?BST_CHECKED:BST_UNCHECKED);refresh(d);
    }
};
LRESULT CALLBACK compareButton(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
    auto* t=(FxEdit*)data;
    if(msg==WM_NCDESTROY){RemoveWindowSubclass(w,compareButton,id);return DefSubclassProc(w,msg,wp,lp);}
    bool next=t->before;
    if(msg==WM_LBUTTONDOWN||(msg==WM_KEYDOWN&&wp==VK_SPACE))next=true;
    else if(msg==WM_LBUTTONUP||msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||msg==WM_KILLFOCUS||(msg==WM_KEYUP&&wp==VK_SPACE))next=false;
    if(next!=t->before){t->before=next;t->queue(GetParent(w));}
    return DefSubclassProc(w,msg,wp,lp);
}
void placeEffects(HWND d){
    RECT r{};GetWindowRect(d,&r);int w=r.right-r.left,h=r.bottom-r.top;
    RECT crop{originX+box.x,originY+box.y,originX+box.x+box.w,originY+box.y+box.h};
    MONITORINFO m{};m.cbSize=sizeof(m);if(!GetMonitorInfoW(MonitorFromRect(&crop,MONITOR_DEFAULTTONEAREST),&m))return;
    auto b=m.rcWork;
    RECT best{};int64_t overlap=INT64_MAX;
    for(POINT pt:std::array<POINT,8>{{{crop.right+8,crop.top},{crop.left-w-8,crop.top},{crop.left,crop.bottom+8},{crop.left,crop.top-h-8},
        {b.left,b.top},{b.right-w,b.top},{b.left,b.bottom-h},{b.right-w,b.bottom-h}}}){
        int x=std::clamp<int>(pt.x,b.left,std::max<int>(b.left,b.right-w));
        int y=std::clamp<int>(pt.y,b.top,std::max<int>(b.top,b.bottom-h));
        RECT candidate{x,y,x+w,y+h},area{};IntersectRect(&area,&candidate,&crop);
        int64_t size=int64_t(area.right-area.left)*(area.bottom-area.top);
        if(size<overlap){best=candidate;overlap=size;}
    }
    SetWindowPos(d,HWND_TOPMOST,best.left,best.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
}
INT_PTR CALLBACK fxProc(HWND d,UINT msg,WPARAM wp,LPARAM lp){
    auto t=(FxEdit*)GetWindowLongPtrW(d,DWLP_USER);
    if(msg==WM_INITDIALOG){
        activePopup=d;
        t=(FxEdit*)lp;SetWindowLongPtrW(d,DWLP_USER,lp);
        for(int i=0;i<7;i++){
            SendDlgItemMessageW(d,610+i,TBM_SETRANGEMIN,FALSE,i<3?-100:i==6?1:0);
            SendDlgItemMessageW(d,610+i,TBM_SETRANGEMAX,FALSE,100);
        }
        const wchar_t* zoom[]={L"1×",L"1,5×",L"2×"};fillCombo(d,620,zoom,0);
        SetWindowSubclass(GetDlgItem(d,626),compareButton,1,(DWORD_PTR)t);
        auto combo=GetDlgItem(d,622);SendMessageW(combo,CB_LIMITTEXT,80,0);
        SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)neutralName);HKEY key;
        if(!RegOpenKeyExW(HKEY_CURRENT_USER,presetKey.c_str(),0,KEY_QUERY_VALUE,&key)){
            for(DWORD i=0;;i++){wchar_t n[81]{};DWORD len=81;auto err=RegEnumValueW(key,i,n,&len,nullptr,nullptr,nullptr,nullptr);
                if(err==ERROR_NO_MORE_ITEMS)break;if(err==ERROR_MORE_DATA)continue;if(err)break;
                Effects tmp;if(getPreset(n,tmp))SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)n);}
            RegCloseKey(key);
        }
        SetWindowTextW(combo,t->name.c_str());placeEffects(d);t->show(d);return TRUE;
    }
    if(!t)return FALSE;
    if(msg==WM_TIMER&&wp==1){
        KillTimer(d,1);t->queued=false;
        try{t->preview();}catch(const std::bad_alloc&){EndDialog(d,0);alert(L"Недостаточно памяти для предпросмотра.");}
        return TRUE;
    }
    if(msg==WM_HSCROLL){
        for(int i=0;i<7;i++)t->e.*fields[i]=(int)SendDlgItemMessageW(d,610+i,TBM_GETPOS,0,0);
        t->refresh(d);return TRUE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){EndDialog(d,0);return TRUE;}
    if(msg!=WM_COMMAND)return FALSE;
    int id=LOWORD(wp);
    if(id==622&&HIWORD(wp)==CBN_SELCHANGE){
        int i=(int)SendDlgItemMessageW(d,622,CB_GETCURSEL,0,0);wchar_t n[81]{};
        if(i>=0){SendDlgItemMessageW(d,622,CB_GETLBTEXT,i,(LPARAM)n);if(getPreset(n,t->e)){t->name=n;t->show(d);}}
        return TRUE;
    }
    if((id==620&&HIWORD(wp)==CBN_SELCHANGE)||id==621){
        int index=(int)SendDlgItemMessageW(d,620,CB_GETCURSEL,0,0);
        if(index>=0)t->e.zoom=100+50*index;
        t->e.nearest=IsDlgButtonChecked(d,621)==BST_CHECKED;t->refresh(d);return TRUE;
    }
    if(id==625){
        t->e={};t->name=neutralName;SetDlgItemTextW(d,622,neutralName);t->show(d);return TRUE;
    }
    if(id==627){
        wchar_t raw[81]{};GetDlgItemTextW(d,622,raw,81);std::wstring name=raw;Effects dummy;
        if(name.empty()||name==neutralName||!getPreset(name,dummy)){
            MessageBoxW(d,L"Выберите сохранённый пользовательский пресет для удаления.",title,MB_OK);return TRUE;
        }
        if(MessageBoxW(d,L"Удалить выбранный пресет?",title,MB_YESNO|MB_ICONQUESTION)!=IDYES)return TRUE;
        auto err=RegDeleteKeyValueW(HKEY_CURRENT_USER,presetKey.c_str(),name.c_str());
        if(err&&err!=ERROR_FILE_NOT_FOUND){systemError(L"Не удалось удалить пресет",err);return TRUE;}
        wchar_t def[81]{};DWORD defSize=sizeof(def);
        if(!RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"DefaultPreset",RRF_RT_REG_SZ,nullptr,def,&defSize)&&name==def)
            RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"DefaultPreset",REG_SZ,neutralName,sizeof(neutralName));
        LRESULT idx=SendDlgItemMessageW(d,622,CB_FINDSTRINGEXACT,-1,(LPARAM)raw);
        if(idx!=CB_ERR)SendDlgItemMessageW(d,622,CB_DELETESTRING,(WPARAM)idx,0);
        t->e={};t->name=neutralName;SetDlgItemTextW(d,622,neutralName);t->show(d);return TRUE;
    }
    if(id!=IDOK&&id!=624)return FALSE;
    t->e.zoom=100+50*(int)SendDlgItemMessageW(d,620,CB_GETCURSEL,0,0);t->e.nearest=IsDlgButtonChecked(d,621)==BST_CHECKED;
    wchar_t raw[81]{};GetDlgItemTextW(d,622,raw,81);std::wstring name=raw;
    Effects saved;bool match=getPreset(name,saved)&&saved==t->e;
    bool startup=IsDlgButtonChecked(d,623)==BST_CHECKED;
    if(id==624||startup){
        if(!match){
            if(name.find_first_not_of(L" \t")==name.npos||name==neutralName||name==L"Вручную"){
                MessageBoxW(d,L"Введите своё имя для пресета.",title,MB_OK);return TRUE;}
            if(getPreset(name,saved)&&MessageBoxW(d,L"Заменить сохранённый пресет?",title,MB_YESNO)!=IDYES)return TRUE;
            auto err=RegSetKeyValueW(HKEY_CURRENT_USER,presetKey.c_str(),name.c_str(),REG_BINARY,&t->e,sizeof t->e);
            if(err){systemError(L"Не удалось сохранить пресет",err);return TRUE;}
            match=true;
            if(SendDlgItemMessageW(d,622,CB_FINDSTRINGEXACT,-1,(LPARAM)raw)==CB_ERR)SendDlgItemMessageW(d,622,CB_ADDSTRING,0,(LPARAM)raw);
        }
        if(id==624){t->name=name;return TRUE;}
        auto err=RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"DefaultPreset",REG_SZ,raw,DWORD((name.size()+1)*sizeof(wchar_t)));
        if(err){systemError(L"Ошибка сохранения выбора",err);return TRUE;}
    }
    t->name=match?name:L"Вручную";EndDialog(d,1);return TRUE;
}
void editEffects(HWND w){
    if(box.w<=0||box.h<=0)return;
    const auto originalFx=fx;FxEdit t{fx,fxName,w};
    auto result=DialogBoxParamW(instance,MAKEINTRESOURCEW(6),w,fxProc,(LPARAM)&t);
    activePopup=nullptr;
    fx=result==1?t.e:originalFx;
    if(result==1)fxName=t.name;
    if(pixels&&IsWindow(w)){rebuild();InvalidateRect(w,nullptr,FALSE);}
}
