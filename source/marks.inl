enum Action {
    Region, Pen, Outline, Arrow, Mosaic, MosaicBrush, Highlighter, EllipseTool, StepTool,
    TextTool, EffectsTool, StyleColor, Width, Undo, Redo, Ratio, FullScreen, PickColor,
    Copy, Save, SaveAs, SaveJpg, Cancel, ToolMenu, MoreMenu,
    TextFont, TextColor, TextSize, TextBold, TextBg,
    RatioFree, Ratio169, Ratio11, Ratio43, Ratio34, Ratio916, Ink0, Ink1, Ink2, Ink3, Ink4, SavePng,
    LastArea, NewArea
};
// Region being repainted right now (null outside WM_PAINT). GDI+ draws are clipped to it so that
// anti-aliased edges are never composited twice onto pixels that were not refreshed.
HRGN paintRegion=nullptr;
inline void clipToPaint(Gdiplus::Graphics& g){if(paintRegion)g.SetClip(paintRegion,Gdiplus::CombineModeIntersect);}
struct Style {COLORREF color; int width; BOOL tinted;};
Style styles[]={
    {RGB(69,224,202),2,0},   // Region
    {RGB(249,83,86),5,0},    // Pen
    {RGB(249,83,86),4,0},    // Outline
    {RGB(249,83,86),5,0},    // Arrow
    {RGB(69,224,202),14,0},  // Mosaic
    {RGB(69,224,202),32,0},  // MosaicBrush
    {RGB(255,226,52),20,0},  // Highlighter
    {RGB(249,83,86),4,0},    // EllipseTool
    {RGB(249,83,86),28,0}    // StepTool
};
constexpr int sizes[]={1,2,3,4,5,8,12,16,20,24,28,32,48,64};
bool isMosaic(Action a){return a==Mosaic||a==MosaicBrush;}
bool freehand(Action a){return a==Pen||a==MosaicBrush||a==Highlighter;}
bool hasStyle(Action a){return a>=Region&&a<=StepTool;}
void loadStyles(){
    decltype(styles) saved{}; DWORD size=sizeof(saved);
    if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"EditorStyles3",RRF_RT_REG_BINARY,nullptr,saved,&size)==ERROR_SUCCESS&&size==sizeof(saved)){
        for(size_t i=0;i<std::size(styles);i++)if(saved[i].width>=1&&saved[i].width<=64&&saved[i].color<=0xffffff)styles[i]=saved[i];
        return;
    }
    Style legacy[6]{}; size=sizeof(legacy);
    if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"EditorStyles2",RRF_RT_REG_BINARY,nullptr,legacy,&size)!=ERROR_SUCCESS||size!=sizeof(legacy))return;
    for(size_t i=0;i<6;i++)if(legacy[i].width>=1&&legacy[i].width<=64&&legacy[i].color<=0xffffff)styles[i]=legacy[i];
}
void storeStyles(){
    auto err=RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"EditorStyles3",REG_BINARY,styles,sizeof(styles));
    if(err!=ERROR_SUCCESS)systemError(L"Не удалось сохранить параметры инструмента",err);
}
struct Mark {Action tool{};Box clip{};Style style{};std::vector<POINT> path{};std::wstring text{};LOGFONTW font{};int number=0;};
enum class Op { Add, Modify, Remove };
struct Change {Op op{}; size_t index{}; Mark before{}; Mark after{};};
std::vector<Mark> marks;
std::vector<Change> history,redoStack;
std::vector<BYTE> original;
void pushChange(Op op,size_t index,Mark before,Mark after){
    history.push_back({op,index,std::move(before),std::move(after)});
    redoStack.clear();
}
int nextStepNumber(){
    int hi=0;
    for(const auto& m:marks)if(m.tool==StepTool)hi=std::max(hi,m.number);
    return hi+1;
}
void setupTextFormat(Gdiplus::StringFormat& fmt){
    fmt.SetFormatFlags(fmt.GetFormatFlags()|Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
}
std::wstring measurableText(const std::wstring& s){
    return (!s.empty()&&s.back()==L'\n')?(s+L" "):s;
}
RECT rectOf(Box b){return {b.x,b.y,b.x+b.w,b.y+b.h};}
RECT markBounds(const Mark& m){
    if(m.path.empty())return {};
    if(m.tool==StepTool){
        int rad=std::max(10,m.style.width/2);auto p=m.path[0];
        return {p.x-rad,p.y-rad,p.x+rad+1,p.y+rad+1};
    }
    RECT r{m.path[0].x,m.path[0].y,m.path[0].x+1,m.path[0].y+1};
    for(auto p:m.path){r.left=std::min(r.left,p.x);r.right=std::max(r.right,p.x+1);r.top=std::min(r.top,p.y);r.bottom=std::max(r.bottom,p.y+1);}
    return r;
}
double distanceTo(POINT p,POINT a,POINT b){
    double dx=b.x-a.x,dy=b.y-a.y,len=dx*dx+dy*dy;
    double t=len?std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/len,0.,1.):0.;
    return std::hypot(p.x-a.x-t*dx,p.y-a.y-t*dy);
}
bool hits(const Mark& m,POINT p,bool interior){
    if(m.path.empty())return false;
    RECT active=(box.w&&box.h)?rectOf(box):rectOf(m.clip);
    if(!PtInRect(&active,p))return false;
    if(m.tool!=TextTool){RECT clip=rectOf(m.clip);if(!PtInRect(&clip,p))return false;}
    int margin=m.style.width/2+5;
    RECT r=markBounds(m);
    if(m.tool==TextTool)return PtInRect(&r,p);
    if(m.tool==StepTool){
        auto c=m.path[0];int rad=std::max(10,m.style.width/2)+4;
        return std::hypot(double(p.x-c.x),double(p.y-c.y))<=rad;
    }
    if(m.tool==Mosaic||m.tool==Outline){
        InflateRect(&r,margin,margin);if(!PtInRect(&r,p))return false;
        InflateRect(&r,-2*margin,-2*margin);
        return interior||!PtInRect(&r,p);
    }
    if(m.tool==EllipseTool){
        double cx=(r.left+r.right-1)*0.5,cy=(r.top+r.bottom-1)*0.5;
        double rx=std::max(1.0,(r.right-r.left-1)*0.5),ry=std::max(1.0,(r.bottom-r.top-1)*0.5);
        double ox=rx+margin,oy=ry+margin;
        double dOut=((p.x-cx)*(p.x-cx))/(ox*ox)+((p.y-cy)*(p.y-cy))/(oy*oy);
        if(dOut>1.0)return false;
        if(interior||rx<=margin||ry<=margin)return true;
        double ix=rx-margin,iy=ry-margin;
        return ((p.x-cx)*(p.x-cx))/(ix*ix)+((p.y-cy)*(p.y-cy))/(iy*iy)>=1.0;
    }
    for(size_t i=0;i<m.path.size();i++)if(distanceTo(p,m.path[i?i-1:0],m.path[i])<=margin)return true;
    return false;
}
void mosaic(HDC dc,const Mark& m){
    auto r=markBounds(m);bool brush=m.tool==MosaicBrush;int width=m.style.width;
    if(brush)InflateRect(&r,(width+1)/2+1,(width+1)/2+1);
    RECT bounds{},clip=rectOf(m.clip);
    if(!IntersectRect(&bounds,&r,&clip))return;
    RECT screen{0,0,screenW,screenH};
    if(!IntersectRect(&r,&bounds,&screen))return;
    if(brush){
        LOGBRUSH lb{BS_SOLID,0,0};
        HPEN pen=ExtCreatePen(PS_GEOMETRIC|PS_SOLID|PS_ENDCAP_ROUND|PS_JOIN_ROUND,std::max(width,2),&lb,0,nullptr);
        if(!pen)return;
        auto old=SelectObject(dc,pen);
        BeginPath(dc);
        if(m.path.size()>1)Polyline(dc,m.path.data(),int(m.path.size()));
        else {auto p=m.path.front();MoveToEx(dc,p.x,p.y,nullptr);LineTo(dc,p.x+1,p.y);}
        EndPath(dc);
        bool valid=WidenPath(dc)&&SelectClipPath(dc,RGN_AND);SelectObject(dc,old);DeleteObject(pen);
        if(!valid)return;
    }
    GdiFlush();
    int tile=brush?std::max(3,width/3):std::max(2,width);
    auto src=reinterpret_cast<const DWORD*>(pixels);
    // Align tiles to a stable grid so dragging up/left or overlapping brush strokes never shimmer.
    int gx0=(r.left/tile)*tile,gy0=(r.top/tile)*tile;
    int cols=(r.right-gx0+tile-1)/tile,rows=(r.bottom-gy0+tile-1)/tile;
    if(cols<=0||rows<=0)return;
    std::vector<DWORD> colors(size_t(cols)*rows);
    int minX=std::max<int>(0,clip.left),maxX=std::min<int>(screenW,clip.right);
    int minY=std::max<int>(0,clip.top),maxY=std::min<int>(screenH,clip.bottom);
    for(int j=0;j<rows;j++)for(int i=0;i<cols;i++){
        int x=std::max(minX,gx0+i*tile),y=std::max(minY,gy0+j*tile);
        int right=std::min(maxX,gx0+(i+1)*tile),bottom=std::min(maxY,gy0+(j+1)*tile);
        if(x>=right){x=std::clamp(gx0+i*tile,0,screenW-1);right=x+1;}
        if(y>=bottom){y=std::clamp(gy0+j*tile,0,screenH-1);bottom=y+1;}
        int red=0,green=0,blue=0,n=(right-x)*(bottom-y);
        for(int yy=y;yy<bottom;yy++)for(int xx=x;xx<right;xx++){
            DWORD v=src[size_t(yy)*screenW+xx];red+=(v>>16)&255;green+=(v>>8)&255;blue+=v&255;
        }
        red/=n;green/=n;blue/=n;
        if(m.style.tinted){
            red=(red*2+GetRValue(m.style.color))/3;green=(green*2+GetGValue(m.style.color))/3;blue=(blue*2+GetBValue(m.style.color))/3;
        }
        colors[size_t(j)*cols+i]=0xFF000000u|(DWORD(red)<<16)|(DWORD(green)<<8)|DWORD(blue);
    }
    auto bi=bitmapInfo(cols,rows);IntersectClipRect(dc,r.left,r.top,r.right,r.bottom);SetStretchBltMode(dc,COLORONCOLOR);
    StretchDIBits(dc,gx0,gy0,cols*tile,rows*tile,0,0,cols,rows,colors.data(),&bi,DIB_RGB_COLORS,SRCCOPY);
}
void drawTextMark(HDC dc,const Mark& m,Box area,int w,int h){
    if(m.path.size()<2||m.text.empty()||area.w<=0||area.h<=0)return;
    using namespace Gdiplus;
    float sx=float(w)/area.w,sy=float(h)/area.h;auto r=markBounds(m);
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.ScaleTransform(sx,sy);g.TranslateTransform(float(-area.x),float(-area.y));
    Box clip=(box.w&&box.h)?box:m.clip;g.SetClip(Rect(clip.x,clip.y,clip.w,clip.h));
    if(w==screenW&&h==screenH&&area.x==0&&area.y==0)clipToPaint(g);
    Font font(dc,&m.font);if(font.GetLastStatus()!=Ok)return;
    StringFormat format(StringFormat::GenericTypographic());setupTextFormat(format);RectF bounds;
    auto measured=measurableText(m.text);
    g.MeasureString(measured.c_str(),-1,&font,PointF(0,0),&format,&bounds);
    if(bounds.Width<=0||bounds.Height<=0)return;
    g.TranslateTransform(float(r.left),float(r.top));
    g.ScaleTransform((r.right-r.left)/bounds.Width,(r.bottom-r.top)/bounds.Height);
    Color fg(255,GetRValue(m.style.color),GetGValue(m.style.color),GetBValue(m.style.color));
    int luma=(int(fg.GetR())*30+int(fg.GetG())*59+int(fg.GetB())*11)/100;
    Color contrast=luma>145?Color(215,18,24,30):Color(225,248,250,252);
    if(m.style.tinted==1){
        SolidBrush bgBrush(contrast);
        float px=std::max(4.f,bounds.Height*0.14f),py=std::max(2.f,bounds.Height*0.06f),rad=std::min(8.f,py*2.5f);
        RectF plate(-px,-py,bounds.Width+2*px,bounds.Height+2*py);
        GraphicsPath path;
        path.AddArc(plate.X,plate.Y,rad*2,rad*2,180,90);
        path.AddArc(plate.GetRight()-rad*2,plate.Y,rad*2,rad*2,270,90);
        path.AddArc(plate.GetRight()-rad*2,plate.GetBottom()-rad*2,rad*2,rad*2,0,90);
        path.AddArc(plate.X,plate.GetBottom()-rad*2,rad*2,rad*2,90,90);
        path.CloseFigure();
        g.FillPath(&bgBrush,&path);
    }else if(m.style.tinted==2){
        Color strokeCol=luma>145?Color(235,12,16,20):Color(235,255,255,255);
        SolidBrush halo(strokeCol);
        float d=std::clamp(bounds.Height*0.045f,1.0f,2.6f);
        for(auto [ox,oy]:std::array<std::pair<float,float>,8>{{{-d,0},{d,0},{0,-d},{0,d},{-d*0.7f,-d*0.7f},{d*0.7f,-d*0.7f},{-d*0.7f,d*0.7f},{d*0.7f,d*0.7f}}})
            g.DrawString(m.text.c_str(),-1,&font,PointF(-bounds.X+ox,-bounds.Y+oy),&format,&halo);
    }
    SolidBrush brush(fg);
    g.DrawString(m.text.c_str(),-1,&font,PointF(-bounds.X,-bounds.Y),&format,&brush);
}
void drawMark(HDC dc,const Mark& m){
    if(m.path.empty()||m.tool==TextTool)return;
    int state=SaveDC(dc);auto clip=rectOf(m.clip);
    IntersectClipRect(dc,clip.left,clip.top,clip.right,clip.bottom);
    if(isMosaic(m.tool))mosaic(dc,m);
    else{
        using namespace Gdiplus;
        Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);clipToPaint(g);
        BYTE alpha=m.tool==Highlighter?92:255;
        Color color(alpha,GetRValue(m.style.color),GetGValue(m.style.color),GetBValue(m.style.color));
        REAL penW=(REAL)(m.tool==Highlighter?std::max(8,m.style.width):m.style.width);
        Gdiplus::Pen stroke(color,penW);stroke.SetLineCap(LineCapRound,LineCapRound,DashCapRound);stroke.SetLineJoin(LineJoinRound);
        auto a=m.path.front(),b=m.path.back();SolidBrush brush(color);
        if(m.tool==StepTool){
            float d=float(std::max(20,m.style.width)),r=d*0.5f;
            int luma=(int(color.GetR())*30+int(color.GetG())*59+int(color.GetB())*11)/100;
            Color fg=luma>165?Color(255,20,24,28):Color(255,255,255,255);
            RectF circle(a.x-r,a.y-r,d,d);
            g.FillEllipse(&brush,circle);
            Gdiplus::Pen ring(fg,std::max(1.5f,d*0.07f));g.DrawEllipse(&ring,circle);
            std::wstring num=std::to_wstring(std::max(1,m.number));
            float fontPx=d*(num.size()>1?0.44f:0.54f);
            Font font(L"Segoe UI",fontPx,FontStyleBold,UnitPixel);
            StringFormat fmt;fmt.SetAlignment(StringAlignmentCenter);fmt.SetLineAlignment(StringAlignmentCenter);
            SolidBrush textBrush(fg);g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.DrawString(num.c_str(),-1,&font,circle,&fmt,&textBrush);
        }else if(m.tool==Outline){
            RECT r=markBounds(m);g.DrawRectangle(&stroke,int(r.left),int(r.top),std::max<int>(1,r.right-r.left-1),std::max<int>(1,r.bottom-r.top-1));
        }else if(m.tool==EllipseTool){
            RECT r=markBounds(m);g.DrawEllipse(&stroke,int(r.left),int(r.top),std::max<int>(1,r.right-r.left-1),std::max<int>(1,r.bottom-r.top-1));
        }else if(m.path.size()==1){
            float d=float(penW);g.FillEllipse(&brush,a.x-d/2,a.y-d/2,d,d);
        }else if(m.tool==Arrow){
            double dx=b.x-a.x,dy=b.y-a.y,len=std::hypot(dx,dy);
            if(len>0){
                double h=std::min(len,std::max(12.,m.style.width*3.6)),half=h*.47;
                double ux=dx/len,uy=dy/len,cx=b.x-ux*h,cy=b.y-uy*h;
                PointF tri[]={{float(b.x),float(b.y)},{float(cx-uy*half),float(cy+ux*half)},{float(cx+uy*half),float(cy-ux*half)}};
                g.DrawLine(&stroke,float(a.x),float(a.y),float(cx+ux*h*.22),float(cy+uy*h*.22));g.FillPolygon(&brush,tri,3);
            }
        }else{
            std::vector<Gdiplus::Point> points;points.reserve(m.path.size());
            for(auto p:m.path)points.emplace_back(p.x,p.y);
            g.DrawLines(&stroke,points.data(),int(points.size()));
        }
    }
    RestoreDC(dc,state);
}
Box cachedBox{}; Effects cachedFx;std::vector<BYTE> cached;
void rebuild(bool interactive=false){
    if(!pixels||original.empty())return;
    GdiFlush();std::memcpy(pixels,original.data(),original.size());
    int bx=std::clamp(box.x,0,screenW),by=std::clamp(box.y,0,screenH);
    int bw=std::clamp(box.w,0,screenW-bx),bh=std::clamp(box.h,0,screenH-by);
    Box safeBox{bx,by,bw,bh};
    if(bw&&bh&&!fx.neutral()){
        auto off=(size_t(by)*screenW+bx)*4;
        if(interactive&&int64_t(bw)*bh>800000){
            auto f=std::sqrt(800000./(double(bw)*bh));
            int w=std::max(1,int(bw*f)),h=std::max(1,int(bh*f));
            std::vector<BYTE> small(size_t(w)*h*4),processed(small.size());
            for(int y=0;y<h;y++)for(int x=0;x<w;x++)
                std::memcpy(small.data()+4*(size_t(y)*w+x),original.data()+off+4*(size_t(y*bh/h)*screenW+x*bw/w),4);
            processArea(small.data(),w*4,processed.data(),w*4,w,h,fx);
            auto bi=bitmapInfo(w,h);SetStretchBltMode(frozenDC,HALFTONE);SetBrushOrgEx(frozenDC,0,0,nullptr);
            StretchDIBits(frozenDC,bx,by,bw,bh,0,0,w,h,processed.data(),&bi,DIB_RGB_COLORS,SRCCOPY);
        }else{
            if(!(cachedBox==safeBox)||!(cachedFx==fx)||cached.empty()){
                cached.resize(size_t(bw)*bh*4);
                processArea(original.data()+off,screenW*4,cached.data(),bw*4,bw,bh,fx);
                cachedFx=fx;cachedBox=safeBox;
            }
            for(int y=0;y<bh;y++)std::memcpy(pixels+off+size_t(y)*screenW*4,cached.data()+size_t(y)*bw*4,size_t(bw)*4);
        }
    }
    for(const auto& m:marks)drawMark(frozenDC,m);
}
// Part of the frozen image a mark can read or change: its bounds with room for round caps, arrow
// heads, step rings and mosaic tiles, limited to the area the mark is clipped to.
RECT markReach(const Mark& m){
    if(m.path.empty()||m.tool==TextTool)return {};
    RECT r=markBounds(m),clip=rectOf(m.clip),reach{};
    int pad=4*m.style.width+24;InflateRect(&r,pad,pad);
    return IntersectRect(&reach,&r,&clip)?reach:RECT{};
}
// Areas refreshed by rebuildArea() that the window has not been asked to repaint yet.
RECT rebuiltDirty{};
// Gives the same pixels as rebuild(), but only inside one rectangle. Moving or resizing a mark calls
// this on every mouse move, so it must not copy the whole screen and redraw every mark each time.
void rebuildArea(RECT area){
    RECT screen{0,0,screenW,screenH},d{};
    if(!pixels||original.empty()||!IntersectRect(&d,&area,&screen))return;
    // A mosaic averages whatever lies beneath it, so each mosaic that meets the area is redone whole.
    for(bool grown=true;grown;){
        grown=false;
        for(const auto& m:marks)if(isMosaic(m.tool)){
            RECT reach=markReach(m),onScreen{},common{},both{};
            if(!IntersectRect(&onScreen,&reach,&screen)||!IntersectRect(&common,&onScreen,&d))continue;
            UnionRect(&both,&d,&onScreen);
            if(!EqualRect(&both,&d)){d=both;grown=true;}
        }
    }
    int bx=std::clamp(box.x,0,screenW),by=std::clamp(box.y,0,screenH);
    int bw=std::clamp(box.w,0,screenW-bx),bh=std::clamp(box.h,0,screenH-by);
    Box safeBox{bx,by,bw,bh};RECT styled{bx,by,bx+bw,by+bh},fxPart{};
    bool effects=bw&&bh&&!fx.neutral()&&IntersectRect(&fxPart,&styled,&d);
    if(effects&&(!(cachedBox==safeBox)||!(cachedFx==fx)||cached.size()!=size_t(bw)*bh*4)){
        rebuild();rebuiltDirty=screen;return;
    }
    GdiFlush();
    for(int y=d.top;y<d.bottom;y++){
        auto off=(size_t(y)*screenW+d.left)*4;
        std::memcpy(pixels+off,original.data()+off,size_t(d.right-d.left)*4);
    }
    if(effects)for(int y=fxPart.top;y<fxPart.bottom;y++)
        std::memcpy(pixels+(size_t(y)*screenW+fxPart.left)*4,cached.data()+(size_t(y-by)*bw+(fxPart.left-bx))*4,size_t(fxPart.right-fxPart.left)*4);
    int state=SaveDC(frozenDC);
    IntersectClipRect(frozenDC,d.left,d.top,d.right,d.bottom);
    for(const auto& m:marks){RECT reach=markReach(m),common{};if(IntersectRect(&common,&reach,&d))drawMark(frozenDC,m);}
    RestoreDC(frozenDC,state);
    RECT all{};UnionRect(&all,&rebuiltDirty,&d);rebuiltDirty=all;
}
void undoMark(){
    if(history.empty())return;
    auto c=std::move(history.back());history.pop_back();
    if(c.op==Op::Remove&&c.index<=marks.size())marks.insert(marks.begin()+c.index,c.before);
    else if(c.op==Op::Modify&&c.index<marks.size())marks[c.index]=c.before;
    else if(c.op==Op::Add&&c.index<marks.size())marks.erase(marks.begin()+c.index);
    redoStack.push_back(std::move(c));
    rebuild();
}
void redoMark(){
    if(redoStack.empty())return;
    auto c=std::move(redoStack.back());redoStack.pop_back();
    if(c.op==Op::Add&&c.index<=marks.size())marks.insert(marks.begin()+c.index,c.after);
    else if(c.op==Op::Modify&&c.index<marks.size())marks[c.index]=c.after;
    else if(c.op==Op::Remove&&c.index<marks.size())marks.erase(marks.begin()+c.index);
    history.push_back(std::move(c));
    rebuild();
}
