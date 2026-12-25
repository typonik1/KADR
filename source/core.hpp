#pragma once
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdio>
#include <cstdint>
#include <string>
struct Box {
    int x,y,w,h;
    bool operator==(const Box&) const = default;
};
// Index 0 is the free selection. New proportions go to the end: the index is stored in the settings.
constexpr std::array<std::array<int,2>,6> ratios{{{0,0},{16,9},{1,1},{4,3},{3,4},{9,16}}};
constexpr int ratioCount=int(ratios.size());
inline Box selection(int x,int y,int endX,int endY,int width,int height,int mode) {
    width=std::max(0,width); height=std::max(0,height);
    x=std::clamp(x,0,width); y=std::clamp(y,0,height);
    int dx=std::clamp(endX,0,width)-x, dy=std::clamp(endY,0,height)-y;
    int w=std::abs(dx),h=std::abs(dy);
    if(mode>0&&mode<int(ratios.size())) {
        auto [a,b]=ratios[size_t(mode)];
        int units=std::min(w/a,h/b);
        w=units*a; h=units*b;
    }
    return {dx<0?x-w:x,dy<0?y-h:y,w,h};
}
// mask bits: 1=Left, 2=Right, 4=Top, 8=Bottom
inline Box resizeBox(Box s,int mask,int dx,int dy,int width,int height,int mode) {
    width=std::max(1,width); height=std::max(1,height);
    if(mode>0&&mode<int(ratios.size())&&mask){
        auto [a,b]=ratios[size_t(mode)];
        bool horizontal=(mask&3)!=0,vertical=(mask&12)!=0;
        int ax=mask&1?s.x+s.w:s.x,ay=mask&4?s.y+s.h:s.y;
        int mx=horizontal?(mask&1?ax:width-ax):width;
        int my=vertical?(mask&4?ay:height-ay):height;
        if(mx<1||my<1)return s;
        const double ratio=double(a)/b;
        int dw=(mask&1)?-dx:dx,dh=(mask&4)?-dy:dy;
        bool byWidth=horizontal&&(!vertical||std::abs(dw)>=std::abs(dh)*ratio);
        auto roundPx=[](double v){return std::max(1,int(v+0.5));};
        int w,h;
        if(byWidth){
            w=std::clamp(s.w+dw,1,mx);h=roundPx(w/ratio);
            if(h>my){h=my;w=std::min(mx,roundPx(h*ratio));}
        }else{
            h=std::clamp(s.h+dh,1,my);w=roundPx(h*ratio);
            if(w>mx){w=mx;h=std::min(my,roundPx(w/ratio));}
        }
        int x=horizontal?(mask&1?ax-w:ax):std::clamp(s.x+(s.w-w)/2,0,width-w);
        int y=vertical?(mask&4?ay-h:ay):std::clamp(s.y+(s.h-h)/2,0,height-h);
        return {x,y,w,h};
    }
    if((mask&3)&&(mask&12)){
        int ax=mask&1?s.x+s.w:s.x,ay=mask&4?s.y+s.h:s.y;
        int ex=mask&1?std::clamp(s.x+dx,0,ax-1):std::clamp(s.x+s.w+dx,ax+1,width);
        int ey=mask&4?std::clamp(s.y+dy,0,ay-1):std::clamp(s.y+s.h+dy,ay+1,height);
        return {std::min(ax,ex),std::min(ay,ey),std::abs(ex-ax),std::abs(ey-ay)};
    }
    int l=s.x, r=s.x+s.w, t=s.y, b=s.y+s.h;
    if(mask&1) l=std::clamp(l+dx,0,r-1);
    if(mask&2) r=std::clamp(r+dx,l+1,width);
    if(mask&4) t=std::clamp(t+dy,0,b-1);
    if(mask&8) b=std::clamp(b+dy,t+1,height);
    return {l,t,r-l,b-t};
}
// The IDAT data of an 8-bit RGB, non-interlaced PNG of exactly w x h; empty for anything else.
inline std::string pngIdat(const std::string& png,int w,int h) {
    auto be=[&](size_t at){
        return (uint32_t(uint8_t(png[at]))<<24)|(uint32_t(uint8_t(png[at+1]))<<16)|(uint32_t(uint8_t(png[at+2]))<<8)|uint32_t(uint8_t(png[at+3]));
    };
    static const char magic[]={char(0x89),'P','N','G',13,10,26,10};
    if(png.size()<33||png.compare(0,8,magic,8)!=0)return {};
    if(be(8)!=13||png.compare(12,4,"IHDR")!=0||be(16)!=uint32_t(w)||be(20)!=uint32_t(h))return {};
    if(png[24]!=8||png[25]!=2||png[26]!=0||png[27]!=0||png[28]!=0)return {};
    std::string out;
    for(size_t at=8;at+12<=png.size();) {
        size_t len=be(at);
        if(len>png.size()-at-12)return {};
        if(png.compare(at+4,4,"IDAT")==0)out.append(png,at+8,len);
        else if(png.compare(at+4,4,"IEND")==0)return out;
        at+=len+12;
    }
    return {};
}
// A zlib stream of stored (uncompressed) blocks: lossless without needing a compressor.
inline std::string zlibStored(const unsigned char* data,size_t n) {
    std::string out;out.reserve(n+n/65535*5+16);
    out.push_back(char(0x78));out.push_back(char(0x01));
    uint32_t a=1,b=0;size_t at=0;
    do {
        size_t len=std::min<size_t>(65535,n-at);
        const char head[5]={char(at+len==n),char(len&255),char(len>>8),char(~len&255),char((~len>>8)&255)};
        out.append(head,5);out.append(reinterpret_cast<const char*>(data)+at,len);
        for(size_t i=0;i<len;) {
            size_t run=std::min<size_t>(5552,len-i);
            for(size_t k=0;k<run;k++){a+=data[at+i+k];b+=a;}
            a%=65521;b%=65521;i+=run;
        }
        at+=len;
    } while(at<n);
    const char tail[4]={char(b>>8),char(b&255),char(a>>8),char(a&255)};
    out.append(tail,4);return out;
}
// One page holding the image 1:1, stored losslessly (Flate). With pngRows the stream is PNG IDAT
// data (row predictors); otherwise it is a zlib stream of plain top-down RGB rows.
inline std::string makePdf(const std::string& image,int w,int h,bool pngRows) {
    w=std::max(1,w); h=std::max(1,h);
    std::string pdf="%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::array<size_t,6> offsets{};
    auto object=[&](int id,const std::string& s){
        offsets[id]=pdf.size();
        pdf+=std::to_string(id)+" 0 obj\n"+s+"\nendobj\n";
    };
    auto W=std::to_string(w),H=std::to_string(h);
    object(1,"<< /Type /Catalog /Pages 2 0 R >>");
    object(2,"<< /Type /Pages /Count 1 /Kids [3 0 R] >>");
    object(3,"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "+W+" "+H+"] /Resources << /XObject << /Im 4 0 R >> >> /Contents 5 0 R >>");
    std::string parms=pngRows?" /DecodeParms << /Predictor 15 /Colors 3 /BitsPerComponent 8 /Columns "+W+" >>":std::string();
    object(4,"<< /Type /XObject /Subtype /Image /Width "+W+" /Height "+H+" /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode"+parms+" /Length "+std::to_string(image.size())+" >>\nstream\n"+image+"\nendstream");
    auto draw="q "+W+" 0 0 "+H+" 0 0 cm /Im Do Q\n";
    object(5,"<< /Length "+std::to_string(draw.size())+" >>\nstream\n"+draw+"endstream");
    auto start=pdf.size();
    pdf+="xref\n0 6\n0000000000 65535 f \n";
    for(size_t i=1;i<offsets.size();++i) {
        char line[32]; std::snprintf(line,sizeof(line),"%010llu 00000 n \n",(unsigned long long)offsets[i]); pdf+=line;
    }
    return pdf+"trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n"+std::to_string(start)+"\n%%EOF\n";
}
