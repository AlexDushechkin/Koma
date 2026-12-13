#pragma once
#include "book.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <codecvt>
#include <locale>
#include <cmath>
#include <stdexcept>

class Paint {
    FT_Library lib{};
    FT_Face fonts[4]{};
    uint16_t* fb;
    int W=PanelW,H=PanelH;
    struct Glyph {FT_Face face;FT_UInt id;int advance;};
    Glyph glyph(char32_t cp,int size,int font){
        auto f=fonts[font];
        auto index=FT_Get_Char_Index(f,cp);
        if(!index){
            f=fonts[3];index=FT_Get_Char_Index(f,cp);
            if(!index){f=fonts[0];index=FT_Get_Char_Index(f,0xfffd);}
        }
        FT_Set_Pixel_Sizes(f,0,size);
        if(FT_Load_Glyph(f,index,FT_LOAD_DEFAULT))
            throw std::runtime_error("FreeType glyph failure");
        return {f,index,int(f->glyph->advance.x>>6)};
    }
public:
    enum {Regular,Bold,Serif};
    enum Align {Left,Center,Right};
    explicit Paint(uint16_t* p):fb(p){
        if(FT_Init_FreeType(&lib)) throw std::runtime_error("FreeType init");
        const char* names[]={"DejaVuSans.ttf","DejaVuSans-Bold.ttf","DejaVuSerif-Bold.ttf","DroidSansFallbackFull.ttf"};
        for(int i=0;i<4;i++) if(FT_New_Face(lib,names[i],0,&fonts[i])) throw std::runtime_error(names[i]);
    }
    void bind(uint16_t* data,int w,int h){fb=data;W=w;H=h;}
    ~Paint(){
        for(auto f:fonts) FT_Done_Face(f);
        FT_Done_FreeType(lib);
    }
    void rect(int x,int y,int w,int h,int v=0){
        if(w<=0||x>=W||x+w<=0)return;
        for(int j=std::max(y,0);j<std::min(y+h,H);++j)
            std::fill(fb+j*W+std::max(0,x),fb+j*W+std::min(x+w,W),gray(v));
    }
    void outline(int x,int y,int w,int h,int t=3){
        rect(x,y,w,t);rect(x,y+h-t,w,t);rect(x,y,t,h);rect(x+w-t,y,t,h);
    }
    void arrow(int x,int y,int d,int n=15,int v=0){
        for(int i=-n;i<=n;++i) rect(x+d*(n/2-abs(i))-2,y+i-2,5,5,v);
    }
    void ribbon(int x,int y,bool filled,int half=21){
        for(int i=-half;i<=half;++i){
            int h=2*half+abs(i)*2/3;
            rect(x+i,y-half-5,1,h);
            if(!filled&&abs(i)<=half-5)rect(x+i,y-half,1,h-11,255);
        }
    }
    void logo(int x,int y,int s){
        rect(x,y,s,s);
        int g=s/12,b=s*5/8;
        rect(x+g,y+g,b-2*g,s-2*g,255);
        rect(x+b,y+g,s-b-g,s/2-g-g/2,255);
        rect(x+b,y+s/2+g/2,s-b-g,s/2-g-g/2,255);
        for(int i=0;i<s-2*g;i++)
            rect(x+g,y+g+i,(b-2*g)*(s-2*g-i)/(s-2*g),1);
    }
    void text(std::string s,int x,int baseline,int size,int font=Regular,
              int maxWidth=PanelH,Align align=Left,int ink=0,int paper=255,bool keepEnd=false){
        std::u32string str;
        try {str=std::wstring_convert<std::codecvt_utf8<char32_t>,char32_t>().from_bytes(s);}
        catch(...){for(unsigned char c:s)str+=c<128?c:0xfffd;}
        int width=0;
        size_t n=0;
        for(auto c:str){
            int a=glyph(c,size,font).advance;
            if(width+a>maxWidth) break;
            width+=a;++n;
        }
        if(n<str.size()){
            int a=glyph(U'…',size,font).advance;
            while(n&&width+a>maxWidth) width-=glyph(str[--n],size,font).advance;
            // Chapter numbers often follow a long series name.
            size_t end=str.size();
            if(keepEnd){
                while(n>0&&width>maxWidth/2)width-=glyph(str[--n],size,font).advance;
                while(end>n){
                    int advance=glyph(str[end-1],size,font).advance;
                    if(width+a+advance>maxWidth)break;
                    width+=advance;
                    --end;
                }
            }
            str.replace(n,end-n,U"…");width+=a;
        }
        if(align==Center)x-=width/2;
        if(align==Right)x-=width;
        for(auto c:str){
            auto g=glyph(c,size,font);
            auto slot=g.face->glyph;
            if(!FT_Render_Glyph(slot,FT_RENDER_MODE_NORMAL)){
                auto& b=slot->bitmap;
                for(int j=0;j<int(b.rows);j++){
                    int py=baseline-slot->bitmap_top+j;
                    if(py<0||py>=H)continue;
                    for(int i=0;i<int(b.width);i++){
                        int px=x+slot->bitmap_left+i;
                        if(px<0||px>=W)continue;
                        int a=b.buffer[j*b.pitch+i];
                        if(a) fb[py*W+px]=gray((a*ink+(255-a)*paper+127)/255);
                    }
                }
            }
            x+=g.advance;
        }
    }
};
