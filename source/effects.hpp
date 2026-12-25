#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
struct Effects {
    int bright=0, contrast=0, sat=0, sharp=0, smooth=0, grain=0, quality=100, zoom=100, nearest=0;
    bool operator==(const Effects&) const = default;
    bool neutral() const { return !(bright||contrast||sat||sharp||smooth||grain); }
    bool valid() const {
        return bright>=-100&&bright<=100&&contrast>=-100&&contrast<=100&&sat>=-100&&sat<=100&&
        sharp>=0&&sharp<=100&&smooth>=0&&smooth<=100&&grain>=0&&grain<=100&&quality>=1&&quality<=100&&
        (zoom==100||zoom==150||zoom==200)&&(nearest==0||nearest==1);
    }
};
inline int outSize(int n,int z){return std::max(1,int((int64_t(n)*z+50)/100));}
// Both surfaces are top-down BGRX. Never read a previously processed pixel.
inline void processArea(const unsigned char* src,int stride,unsigned char* dst,int ds,int w,int h,const Effects& e){
    int lut[256];
    for(int c=0;c<256;c++)lut[c]=std::clamp((c-128)*(100+e.contrast)/100+128+e.bright*2,0,255);
    const bool filter=e.smooth||e.sharp, hasGrain=e.grain!=0, hasSat=e.sat!=0;
    for(int y=0;y<h;y++){
        auto row=src+y*size_t(stride);auto out=dst+y*size_t(ds);
        if(e.neutral()){std::memcpy(out,row,size_t(w)*4);continue;}
        if(!filter&&!hasSat&&!hasGrain){
            for(int x=0;x<w;x++){
                auto p=row+4*x;auto o=out+4*x;
                o[0]=(unsigned char)lut[p[0]];o[1]=(unsigned char)lut[p[1]];o[2]=(unsigned char)lut[p[2]];o[3]=p[3];
            }
            continue;
        }
        for(int x=0;x<w;x++){
            auto p=row+4*x;int rgb[3];
            int noise=0;
            if(hasGrain){
                uint32_t hash=uint32_t(x)*0x9e3779b9u+uint32_t(y)*0x85ebca6bu;
                hash^=hash>>16;hash*=0x7feb352du;hash^=hash>>15;
                noise=(int(hash&255)-128)*e.grain/400;
            }
            const int dLeft=x?-4:0, dRight=x+1<w?4:0, dUp=y?-stride:0, dDown=y+1<h?stride:0;
            for(int c=0;c<3;c++){
                int v=p[c];
                if(filter){
                    int sum=0,count=1;
                    for(int delta:{dLeft,dRight,dUp,dDown}){
                        int q=p[delta+c];if(std::abs(q-v)<=32){sum+=q;count++;}
                    }
                    int filtered=v+(((sum+v)/count)-v)*e.smooth/100;
                    int avg=(p[dLeft+c]+p[dRight+c]+p[dUp+c]+p[dDown+c])/4;
                    v=filtered+(v-avg)*e.sharp/100;
                }
                rgb[c]=lut[std::clamp(v,0,255)];
            }
            if(hasSat||hasGrain){
                int l=(29*rgb[0]+150*rgb[1]+77*rgb[2])/256;
                for(int c=0;c<3;c++)out[4*x+c]=(unsigned char)std::clamp(l+(rgb[c]-l)*(100+e.sat)/100+noise,0,255);
            }else{
                out[4*x]=(unsigned char)rgb[0];out[4*x+1]=(unsigned char)rgb[1];out[4*x+2]=(unsigned char)rgb[2];
            }
            out[4*x+3]=p[3];
        }
    }
}
