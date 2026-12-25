HWND textEdit{};
HFONT inputFont{};
Mark draft, draftBase;
size_t selectedText=SIZE_MAX,editingIndex=SIZE_MAX;
COLORREF textColor=RGB(255,255,255);
BOOL textBg=0;
constexpr UINT finishTextMsg=WM_APP+20;
bool textSelected(){return selectedText<marks.size()&&marks[selectedText].tool==TextTool;}
bool sameFont(const LOGFONTW& a,const LOGFONTW& b){
    return a.lfHeight==b.lfHeight&&a.lfWidth==b.lfWidth&&a.lfEscapement==b.lfEscapement&&
        a.lfOrientation==b.lfOrientation&&a.lfWeight==b.lfWeight&&a.lfItalic==b.lfItalic&&
        a.lfUnderline==b.lfUnderline&&a.lfStrikeOut==b.lfStrikeOut&&a.lfCharSet==b.lfCharSet&&
        a.lfOutPrecision==b.lfOutPrecision&&a.lfClipPrecision==b.lfClipPrecision&&
        a.lfQuality==b.lfQuality&&a.lfPitchAndFamily==b.lfPitchAndFamily&&
        wcscmp(a.lfFaceName,b.lfFaceName)==0;
}
void closeTyping(){
    if(textEdit){auto w=textEdit;textEdit=nullptr;DestroyWindow(w);}
    if(inputFont){DeleteObject(inputFont);inputFont=nullptr;}
    editingIndex=SIZE_MAX;
}
void sizeText(Mark& m,const Mark* from=nullptr){
    auto extent=textExtent(m);float sx=1,sy=1;
    if(from){auto old=textExtent(*from);auto r=markBounds(*from);
        if(old.Width>0&&old.Height>0){sx=(r.right-r.left)/old.Width;sy=(r.bottom-r.top)/old.Height;}}
    auto p=m.path.front();m.path.resize(2);m.path.back()={p.x+std::clamp(int(ceil(extent.Width*sx)),4,32768)-1,
        p.y+std::clamp(int(ceil(extent.Height*sy)),4,32768)-1};
}
std::wstring inputText(){
    if(!textEdit)return {};
    int n=GetWindowTextLengthW(textEdit);std::wstring v(n+1,L'\0');
    v.resize(GetWindowTextW(textEdit,v.data(),n+1));return v;
}
void placeTextInput(){
    if(!textEdit)return;
    draft.text=inputText();
    sizeText(draft,editingIndex<marks.size()?&draftBase:nullptr);
    InvalidateRect(GetParent(textEdit),nullptr,FALSE);
}
void updateInputFont(){
    auto h=CreateFontIndirectW(&draft.font);
    if(h){SendMessageW(textEdit,WM_SETFONT,(WPARAM)h,TRUE);if(inputFont)DeleteObject(inputFont);inputFont=h;}
    placeTextInput();InvalidateRect(textEdit,nullptr,TRUE);
}
LRESULT CALLBACK typingProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(msg==WM_KEYDOWN&&(wp==VK_ESCAPE||(wp==VK_RETURN&&!(GetKeyState(VK_SHIFT)&0x8000)))){
        SendMessageW(GetParent(w),finishTextMsg,wp==VK_RETURN,0);return 0;
    }
    if(msg==WM_CHAR&&(wp==VK_ESCAPE||wp==127||(wp==VK_RETURN&&!(GetKeyState(VK_SHIFT)&0x8000))))return 0;
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(w,typingProc,id);
    if(msg==WM_CHAR&&wp==1)return 0;
    if(msg==WM_KEYDOWN&&wp=='A'&&(GetKeyState(VK_CONTROL)&0x8000)){
        SendMessageW(w,EM_SETSEL,0,-1);InvalidateRect(GetParent(w),nullptr,FALSE);return 0;
    }
    if(msg==WM_KEYDOWN&&wp==VK_BACK&&(GetKeyState(VK_CONTROL)&0x8000)){
        DWORD a=0,b=0;SendMessageW(w,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
        if(a==b&&a>0){
            int len=GetWindowTextLengthW(w);std::wstring s(size_t(len)+1,L'\0');
            s.resize(GetWindowTextW(w,s.data(),len+1));
            size_t pos=std::min<size_t>(a,s.size());
            while(pos>0&&(s[pos-1]==L' '||s[pos-1]==L'\t'||s[pos-1]==L'\n'||s[pos-1]==L'\r'))--pos;
            while(pos>0&&s[pos-1]!=L' '&&s[pos-1]!=L'\t'&&s[pos-1]!=L'\n'&&s[pos-1]!=L'\r')--pos;
            SendMessageW(w,EM_SETSEL,pos,a);
        }
        SendMessageW(w,EM_REPLACESEL,TRUE,(LPARAM)L"");
        InvalidateRect(GetParent(w),nullptr,FALSE);return 0;
    }
    auto result=DefSubclassProc(w,msg,wp,lp);
    if(msg==WM_KEYDOWN||msg==WM_CHAR||msg==EM_SETSEL)InvalidateRect(GetParent(w),nullptr,FALSE);
    return result;
}
void startTyping(HWND w,POINT p,size_t idx=SIZE_MAX){
    editingIndex=idx;
    if(idx<marks.size()){draft=marks[idx];draftBase=draft;selectedText=idx;}
    else{draft={TextTool,box,{textColor,1,textBg},{p},{},lastFont,0};selectedText=SIZE_MAX;}
    p=draft.path.front();
    textEdit=CreateWindowExW(0,L"EDIT",draft.text.c_str(),WS_CHILD|WS_VISIBLE|WS_BORDER|ES_MULTILINE|ES_WANTRETURN|ES_AUTOHSCROLL|ES_AUTOVSCROLL,
        -8192,-8192,4096,128,w,(HMENU)701,instance,nullptr);
    if(!textEdit){editingIndex=SIZE_MAX;return;}
    SendMessageW(textEdit,EM_SETLIMITTEXT,4096,0);SetWindowSubclass(textEdit,typingProc,1,0);updateInputFont();
    SetFocus(textEdit);SendMessageW(textEdit,EM_SETSEL,(WPARAM)-1,-1);InvalidateRect(w,nullptr,FALSE);
}
void finishTyping(HWND w,bool accept){
    if(!textEdit)return;
    draft.text=inputText();auto idx=editingIndex;closeTyping();
    if(accept&&draft.text.find_first_not_of(L" \t\r\n")!=std::wstring::npos){
        if(box.w&&box.h)draft.clip=box;
        sizeText(draft,idx<marks.size()?&draftBase:nullptr);
        if(idx<marks.size()){
            if(draft.text!=marks[idx].text||draft.style.color!=marks[idx].style.color||draft.style.tinted!=marks[idx].style.tinted||!sameFont(draft.font,marks[idx].font)){
                auto prev=marks[idx];marks[idx]=draft;pushChange(Op::Modify,idx,std::move(prev),marks[idx]);
            }
            selectedText=idx;
        }else{
            selectedText=marks.size();
            pushChange(Op::Add,marks.size(),{},draft);
            marks.push_back(std::move(draft));
        }
    }
    SetFocus(w);InvalidateRect(w,nullptr,FALSE);
}
COLORREF activeTextColor(){return textEdit?draft.style.color:textSelected()?marks[selectedText].style.color:textColor;}
BOOL activeTextBg(){return textEdit?draft.style.tinted:textSelected()?marks[selectedText].style.tinted:textBg;}
void textStyle(HWND w,Action action){
    Mark next{};bool selected=textSelected();
    if(textEdit)next=draft;else if(selected)next=marks[selectedText];
    else{next.font=lastFont;next.style.color=textColor;next.style.tinted=textBg;}
    bool ok=false;
    if(action==TextBold){next.font.lfWeight=next.font.lfWeight>=FW_BOLD?FW_NORMAL:FW_BOLD;ok=true;}
    else if(action==TextBg){
        HMENU menu=CreatePopupMenu();if(!menu)return;
        const wchar_t* modes[]={L"Без фона",L"Контрастная подложка",L"Контур вокруг букв"};
        for(int i=0;i<3;i++)AppendMenuW(menu,MF_STRING|(next.style.tinted==i?MF_CHECKED:0),i+1,modes[i]);
        POINT p;GetCursorPos(&p);int id=TrackPopupMenu(menu,TPM_RETURNCMD,p.x,p.y,0,w,nullptr);DestroyMenu(menu);
        if(id>=1&&id<=3){next.style.tinted=id-1;ok=true;}
    }else if(action==TextSize||action==TextColor){
        HMENU menu=CreatePopupMenu();if(!menu)return;
        constexpr COLORREF colors[]={RGB(255,255,255),RGB(0,0,0),RGB(255,80,78),RGB(255,208,42),RGB(79,192,109),RGB(77,160,255)};
        const wchar_t* names[]={L"Белый",L"Чёрный",L"Красный",L"Жёлтый",L"Зелёный",L"Синий"};
        if(action==TextColor){for(int i=0;i<6;i++)AppendMenuW(menu,MF_STRING|(colors[i]==next.style.color?MF_CHECKED:0),i+1,names[i]);
            AppendMenuW(menu,MF_SEPARATOR,0,nullptr);AppendMenuW(menu,MF_STRING,1000,L"Другой цвет…");}
        else for(int px:{10,12,14,16,20,24,28,32,36,48,64,80,96,128})AppendMenuW(menu,MF_STRING|(px==abs(next.font.lfHeight)?MF_CHECKED:0),px,(std::to_wstring(px)+L" px").c_str());
        POINT p;GetCursorPos(&p);int id=TrackPopupMenu(menu,TPM_RETURNCMD,p.x,p.y,0,w,nullptr);DestroyMenu(menu);ok=id!=0;
        if(ok&&action==TextSize)next.font.lfHeight=-id;
        else if(id>0&&id<7)next.style.color=colors[id-1];
        else if(id==1000){static COLORREF custom[16]{};CHOOSECOLORW cc{};cc.lStructSize=sizeof(cc);cc.hwndOwner=w;cc.lpCustColors=custom;
            cc.rgbResult=next.style.color;cc.Flags=CC_FULLOPEN|CC_RGBINIT;activePopup=w;ok=ChooseColorW(&cc)!=FALSE;activePopup=nullptr;if(ok)next.style.color=cc.rgbResult;}
    }else{
        CHOOSEFONTW cf{};cf.lStructSize=sizeof(cf);cf.hwndOwner=w;cf.lpLogFont=&next.font;
        cf.Flags=CF_SCREENFONTS|CF_INITTOLOGFONTSTRUCT|CF_LIMITSIZE|CF_SCALABLEONLY;cf.nSizeMin=6;cf.nSizeMax=144;
        activePopup=w;ok=ChooseFontW(&cf)!=FALSE;activePopup=nullptr;
    }
    if(ok){
        lastFont=next.font;textColor=next.style.color;textBg=next.style.tinted;
        if(textEdit){draft.font=next.font;draft.style.color=next.style.color;draft.style.tinted=next.style.tinted;updateInputFont();}
        else if(selected){
            if(box.w&&box.h)next.clip=box;
            sizeText(next,&marks[selectedText]);
            auto prev=marks[selectedText];marks[selectedText]=next;
            pushChange(Op::Modify,selectedText,std::move(prev),marks[selectedText]);
        }
    }
    if(textEdit)SetFocus(textEdit);
    InvalidateRect(w,nullptr,FALSE);
}
const LOGFONTW& activeFont(){return textEdit?draft.font:textSelected()?marks[selectedText].font:lastFont;}
struct TextCursorMap {
    Gdiplus::Graphics g;Gdiplus::Font f;Gdiplus::StringFormat fmt;
    std::vector<size_t> lines{0};float sx=1,sy=1,lh;POINT origin;
    TextCursorMap():g(frozenDC),f(frozenDC,&draft.font),fmt(Gdiplus::StringFormat::GenericTypographic()),origin(draft.path.front()){
        auto extent=textExtent(draft);auto r=markBounds(draft);
        if(extent.Width>0&&extent.Height>0){sx=(r.right-r.left)/extent.Width;sy=(r.bottom-r.top)/extent.Height;}
        lh=std::max(1.f,f.GetHeight(&g)*sy);
        setupTextFormat(fmt);
        for(size_t i=0;i<draft.text.size();i++)if(draft.text[i]==L'\n')lines.push_back(i+1);
    }
    size_t end(size_t line)const{auto n=line+1<lines.size()?lines[line+1]-1:draft.text.size();
        if(n>lines[line]&&draft.text[n-1]==L'\r')--n;return n;}
    int x(size_t line,size_t pos){
        auto start=lines[line];int n=int(std::min(end(line),pos)-start);Gdiplus::RectF b{};
        if(n)g.MeasureString(draft.text.data()+start,n,&f,Gdiplus::PointF(0,0),&fmt,&b);
        return origin.x+int(std::lround(b.Width*sx));
    }
    size_t hit(POINT p){
        size_t l=std::clamp<int>(int(std::floor((p.y-origin.y)/lh)),0,int(lines.size()-1));
        size_t lo=lines[l],hi=end(l);
        while(lo<hi){size_t m=(lo+hi)/2;if(p.x>(x(l,m)+x(l,m+1))/2)lo=m+1;else hi=m;}
        if(lo>lines[l]&&lo<end(l)&&draft.text[lo]>=0xDC00&&draft.text[lo]<=0xDFFF)--lo;
        return lo;
    }
};
void paintDraft(HDC dc,bool feedback=true){
    if(!textEdit)return;
    auto state=SaveDC(dc);auto r=rectOf(box);IntersectClipRect(dc,r.left,r.top,r.right,r.bottom);
    drawTextMark(dc,draft,{0,0,screenW,screenH},screenW,screenH);
    if(feedback){
        TextCursorMap m;DWORD a=0,b=0;SendMessageW(textEdit,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
        for(size_t i=0;i<m.lines.size();i++){
            size_t left=std::max<size_t>(a,m.lines[i]),right=std::min<size_t>(b,m.end(i));
            if(left>right||(a!=b&&left==right))continue;
            int x=m.x(i,left),y=m.origin.y+int(i*m.lh);
            RECT caret{x,y,a==b?x+2:m.x(i,right),y+std::max(1,int(m.lh))};InvertRect(dc,&caret);
        }
    }
    RestoreDC(dc,state);
}
bool dragSelecting=false;size_t selectAnchor=0;
void positionCaret(POINT pt,bool extend){
    TextCursorMap m;auto pos=m.hit(pt);if(!extend)selectAnchor=pos;
    SendMessageW(textEdit,EM_SETSEL,selectAnchor,pos);SetFocus(textEdit);InvalidateRect(overlay,nullptr,FALSE);
}

void selectWordAt(POINT pt){
    if(!textEdit||draft.text.empty())return;
    TextCursorMap map;auto n=draft.text.size();auto pos=std::min(map.hit(pt),n-1);
    auto group=[](wchar_t c){
        WORD v=0;GetStringTypeW(CT_CTYPE1,&c,1,&v);
        return (v&C1_SPACE)?0:((v&(C1_ALPHA|C1_DIGIT))||c==L'_')?1:2;
    };
    size_t a=pos,b=pos+1;int cls=group(draft.text[pos]);
    while(a&&group(draft.text[a-1])==cls)--a;
    while(b<n&&group(draft.text[b])==cls)++b;
    selectAnchor=a;SendMessageW(textEdit,EM_SETSEL,a,b);SetFocus(textEdit);InvalidateRect(overlay,nullptr,FALSE);
}
