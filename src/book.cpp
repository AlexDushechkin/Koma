#include "book.hpp"
#include <cstdio>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <setjmp.h>
#include <jpeglib.h>
#include <png.h>
#include <webp/decode.h>
#include <minizip/unzip.h>

using namespace std;
using Bytes=vector<unsigned char>;
static unsigned char lowerASCII(unsigned char c) { return c>='A'&&c<='Z'?c+32:c; }
string suffix(const string& s) {
    auto p=s.rfind('.');
    if(p==string::npos) return {};
    string ext=s.substr(p);
    transform(ext.begin(),ext.end(),ext.begin(),lowerASCII);
    return ext;
}
// Compare runs of digits by magnitude without converting potentially huge values.
bool natural(const string& a,const string& b) {
    auto digit=[](char c){return c>='0'&&c<='9';};
    size_t i=0,j=0;
    while(i<a.size()&&j<b.size()){
        if(digit(a[i])&&digit(b[j])){
            while(i<a.size()&&a[i]=='0') ++i;
            while(j<b.size()&&b[j]=='0') ++j;
            auto p=i,q=j;
            while(i<a.size()&&digit(a[i])) ++i;
            while(j<b.size()&&digit(b[j])) ++j;
            if(i-p!=j-q) return i-p<j-q;
            int c=a.compare(p,i-p,b,q,j-q);
            if(c) return c<0;
        } else {
            auto x=lowerASCII(a[i++]), y=lowerASCII(b[j++]);
            if(x!=y) return x<y;
        }
    }
    if(i==a.size()&&j==b.size()) return a<b;
    return i==a.size();
}
struct Raster { int w=0,h=0; Bytes data; };
static void checkSize(unsigned w,unsigned h) {
    if(!w||!h||w>32768||h>32768||uint64_t(w)*h>40000000)
        throw runtime_error("Image is too large");
}

struct Jpeg {
    jpeg_decompress_struct c{};
    jpeg_error_mgr errors{};
    jmp_buf buf;
    Jpeg() {
        c.err=jpeg_std_error(&errors);
        errors.error_exit=[](j_common_ptr p) {
            longjmp(static_cast<Jpeg*>(p->client_data)->buf,1);
        };
        c.client_data=this;
    }
    ~Jpeg(){ if(c.mem) jpeg_destroy_decompress(&c); }
    // C library errors jump only inside this method. Objects are owned by caller.
    void read(const Bytes& src,Raster& out, Size size){
        if(setjmp(buf)) throw runtime_error("JPEG decoding failed");
        jpeg_create_decompress(&c);
        jpeg_mem_src(&c,src.data(),src.size());
        jpeg_read_header(&c,TRUE);
        checkSize(c.image_width,c.image_height);
        c.out_color_space=JCS_GRAYSCALE;
        c.scale_denom=8;
        double scale=min(double(size.w)/c.image_width,double(size.h-52)/c.image_height);
        c.scale_num=clamp(int(ceil(scale*8)),1,8);
        jpeg_start_decompress(&c);
        out.w=c.output_width; out.h=c.output_height;
        out.data.resize(out.w*out.h);
        while(c.output_scanline<c.output_height) {
            JSAMPROW row=&out.data[c.output_scanline*out.w];
            jpeg_read_scanlines(&c,&row,1);
        }
        jpeg_finish_decompress(&c);
    }
};
static Raster decode(const Bytes& src,Size size) {
    Raster out;
    if(src.size()<12) throw runtime_error("Damaged image");
    if(src[0]==255&&src[1]==216){
        Jpeg decoder;
        decoder.read(src,out,size);
        return out;
    }
    Bytes rgba;
    if(!png_sig_cmp(src.data(),0,8)){
        png_image p{}; p.version=PNG_IMAGE_VERSION;
        unique_ptr<png_image,decltype(&png_image_free)> cleanup(&p,png_image_free);
        if(!png_image_begin_read_from_memory(&p,src.data(),src.size()))
            throw runtime_error("PNG decoding failed");
        checkSize(p.width,p.height);
        out.w=p.width; out.h=p.height;
        p.format=PNG_FORMAT_RGBA;
        rgba.resize(PNG_IMAGE_SIZE(p));
        if(!png_image_finish_read(&p,nullptr,rgba.data(),0,nullptr))
            throw runtime_error("PNG decoding failed");
    } else {
        if(!WebPGetInfo(src.data(),src.size(),&out.w,&out.h))
            throw runtime_error("Unsupported image format");
        checkSize(out.w,out.h);
        rgba.resize(size_t(out.w)*out.h*4);
        if(!WebPDecodeRGBAInto(src.data(),src.size(),rgba.data(),rgba.size(),out.w*4))
            throw runtime_error("WebP decoding failed");
    }
    out.data.resize(out.w*out.h);
    for(size_t i=0;i<out.data.size();i++){
        const auto* p=&rgba[i*4];
        int v=(77*p[0]+150*p[1]+29*p[2]+128)>>8;
        out.data[i]=255-((255-v)*p[3]+127)/255;
    }
    return out;
}

// Area integration for screentones, linear interpolation for enlargement.
// Construct fixed-point weights once per axis. Each span sums to 4096.
struct Filter {
    struct Span { int first,start,end; };
    vector<Span> spans;
    vector<int> weights;
    Filter(int src,int dst){
        for(int i=0;i<dst;++i){
            int start=weights.size(),first;
            if(src>dst){
                first=i*src/dst;
                int last=((i+1)*src-1)/dst, prev=0;
                for(int k=first;k<=last;k++){
                    int acc=(int64_t(min((k+1)*dst-i*src,src))*4096+src/2)/src;
                    weights.push_back(acc-prev);
                    prev=acc;
                }
            }else{
                double x=clamp((i+.5)*src/dst-.5,0.,double(src-1));
                first=int(x);
                int f=int((x-first)*4096+.5);
                weights.push_back(4096-f);
                if(f) weights.push_back(f);
            }
            spans.push_back({first,start,int(weights.size())});
        }
    }
};
static Bytes scalePage(const Raster& img,Size size) {
    const int W=size.w,H=size.h,PAGE_H=H-52;
    double s=min(double(size.w)/img.w,double(size.h-52)/img.h);
    int w=max(1,int(round(img.w*s))), h=max(1,int(round(img.h*s)));
    int left=(W-w)/2, top=(PAGE_H-h)/2;
    Bytes result(W*H,255);
    Filter fx(img.w,w),fy(img.h,h);
    Bytes tmp(w*img.h);
    for(int y=0;y<img.h;y++){
        auto row=img.data.data()+img.w*y;
        for(int x=0;x<w;x++){
            auto r=fx.spans[x];
            int a=2048;
            for(int j=r.start;j<r.end;++j) a+=row[r.first++]*fx.weights[j];
            tmp[y*w+x]=a>>12;
        }
    }
    vector<int> sum(w);
    for(int y=0;y<h;y++){
        auto r=fy.spans[y];
        fill(sum.begin(),sum.end(),2048);
        for(int j=r.start;j<r.end;++j){
            auto row=tmp.data()+w*r.first++;
            int weight=fy.weights[j];
            for(int x=0;x<w;x++) sum[x]+=row[x]*weight;
        }
        auto dst=result.data()+(top+y)*W+left;
        for(int x=0;x<w;x++) dst[x]=sum[x]>>12;
    }
    return result;
}

struct Book::Impl {
    struct Entry {string name; unz64_file_pos pos; uint64_t bytes; uint32_t crc;};
    uint64_t key=14695981039346656037ULL;
    unique_ptr<void,decltype(&unzClose)> zip;
    vector<Entry> pages;
    mutex mu;
    condition_variable cv;
    int current=-1, direction=1;
    bool stop=false,wide=false;
    map<int,shared_ptr<Page>> cache;
    thread worker;

    explicit Impl(const string& path):zip(unzOpen64(path.c_str()),unzClose) {
        if(!zip) throw runtime_error("Cannot open CBZ");
        auto z=zip.get();
        int rc=unzGoToFirstFile(z);
        size_t names=0, entries=0;
        while(rc==UNZ_OK){
            if(++entries>50000) throw runtime_error("Too many files");
            char buf[4097]={};
            unz_file_info64 info{};
            if(unzGetCurrentFileInfo64(z,&info,buf,sizeof buf,nullptr,0,nullptr,0)!=UNZ_OK)
                throw runtime_error("Invalid CBZ index");
            if(info.size_filename<=4096){
                string name(buf,info.size_filename);
                replace(name.begin(),name.end(),'\\','/');
                auto ext=suffix(name);
                if((ext==".jpg"||ext==".jpeg"||ext==".png"||ext==".webp") &&
                    name[0]!='.'&&name.find("/.")==string::npos &&
                    ("/"+name).find("/__MACOSX/")==string::npos){
                    names+=name.size();
                    if(names>8*1024*1024) throw runtime_error("CBZ index is too large");
                    unz64_file_pos pos{};
                    if(unzGetFilePos64(z,&pos)!=UNZ_OK) throw runtime_error("Invalid CBZ offset");
                    pages.push_back({name,pos,info.uncompressed_size,uint32_t(info.crc)});
                }
            }
            rc=unzGoToNextFile(z);
        }
        if(rc!=UNZ_END_OF_LIST_OF_FILE) throw runtime_error("Damaged CBZ archive");
        if(pages.empty()) throw runtime_error("No JPEG, PNG or WebP pages found");
        stable_sort(pages.begin(),pages.end(),[](auto& a,auto& b){return natural(a.name,b.name);});
        // FNV-1a over the ordered CRC32 and uncompressed size of each image.
        // No path, archive metadata, or extra image reads are involved.
        auto add=[this](uint64_t value,int bytes){
            for(int i=0;i<bytes;++i){
                key^=value&255;
                key*=1099511628211ULL;
                value>>=8;
            }
        };
        for(const auto& entry:pages){add(entry.crc,4);add(entry.bytes,8);}
        worker=thread(&Impl::run,this);
    }
    ~Impl() {
        {lock_guard<mutex> lock(mu);stop=true;}
        cv.notify_all();
        worker.join();
    }
    Bytes extract(const Entry& e){
        if(!e.bytes||e.bytes>64*1024*1024) throw runtime_error("Invalid file size");
        Bytes bytes(e.bytes);
        auto z=zip.get();
        if(unzGoToFilePos64(z,&e.pos)!=UNZ_OK||unzOpenCurrentFile(z)!=UNZ_OK)
            throw runtime_error("Cannot extract page");
        size_t total=0;
        while(total<bytes.size()){
            int n=unzReadCurrentFile(z,bytes.data()+total,bytes.size()-total);
            if(n<=0) break;
            total+=n;
        }
        if(unzCloseCurrentFile(z)!=UNZ_OK||total!=bytes.size())
            throw runtime_error("Damaged page in CBZ");
        return bytes;
    }
    // Only the worker touches minizip after indexing, including on rapid reversal.
    void run(){
        unique_lock<mutex> lock(mu);
        while(!stop){
            int target=-1;
            if(current>=0) for(int i:{current,current+direction,current-direction}){
                if(i>=0&&i<int(pages.size())&&!cache.count(i)){target=i;break;}
            }
            if(target<0){ cv.wait(lock);continue; }
            const bool layout=wide;
            const Size size(layout);
            lock.unlock();
            auto page=make_shared<Page>();
            try {page->pixels=scalePage(decode(extract(pages[target]),size),size);}
            catch(const exception& e){page->error=e.what();}
            lock.lock();
            if(layout==wide&&abs(target-current)<=1) cache[target]=move(page);
            cv.notify_all();
        }
    }
};
Book::Book(const string& path):impl(make_unique<Impl>(path)){}
Book::~Book()=default;
uint64_t Book::identity() const {return impl->key;}
int Book::count() const {return int(impl->pages.size());}
shared_ptr<const Page> Book::get(int i,bool wide) {
    auto& p=*impl;
    unique_lock<mutex> lock(p.mu);
    if(i<0||i>=count()) throw out_of_range("Invalid page number");
    if(p.wide!=wide){p.cache.clear();p.wide=wide;}
    p.direction=i<p.current?-1:1;
    p.current=i;
    for(auto it=p.cache.begin();it!=p.cache.end();){
        if(abs(it->first-i)>1) it=p.cache.erase(it);
        else ++it;
    }
    p.cv.notify_all();
    p.cv.wait(lock,[&]{return p.cache.count(i)>0;});
    return p.cache.at(i);
}
