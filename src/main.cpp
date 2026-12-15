#include "storage.hpp"
#include "screen.hpp"
#include "paint.hpp"
#include "progress.hpp"
#include "bookmarks.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <cstdio>
#include <array>
#include <ctime>
#include <chrono>
#include <cmath>
using namespace std;
namespace fs=std::filesystem;
constexpr int TOP=304;
constexpr int M=64;
constexpr int CountInk=70;
struct File {string name;bool dir;string count;};

static string countVolumes(const fs::path& path){
    error_code ec;
    size_t count=0;
    for(fs::directory_iterator it(path,ec);!ec&&it!=fs::directory_iterator();it.increment(ec)){
        string name=it->path().filename().string();
        if(name.empty()||name[0]=='.'||suffix(name)!=".cbz")continue;
        if(fs::is_regular_file(it->symlink_status(ec)))++count;
        if(ec)break;
    }
    return ec?"–":to_string(count);
}
static string readBattery(){
    auto capacity=[](const fs::path& file)->string{
        int v;
        if(ifstream(file)>>v&&v>=0&&v<=100)return to_string(v)+"%";
        return {};
    };
    const char* test=getenv("KOMA_TEST_POWER");
    fs::path root=test?test:"/sys/class/power_supply";
    auto value=capacity(root/"max77818_battery/capacity");
    if(!value.empty())return value;
    error_code ec;
    for(fs::directory_iterator it(root,ec);!ec&&it!=fs::directory_iterator();it.increment(ec)){
        string type,scope;
        ifstream(it->path()/"type")>>type;
        ifstream(it->path()/"scope")>>scope;
        if(type!="Battery"||scope=="Device")continue;
        value=capacity(it->path()/"capacity");
        if(!value.empty())return value;
    }
    return "--%";
}
struct Level {fs::path path;int offset=0;};
class Koma {
    Screen screen;
    bool wide=false;
    int W=PanelW,H=PanelH,ROWS=10,ROW=117,FOOT=1474,CONTROL=1740;
    Paint p{screen.pixels};
    vector<Level> levels;
    vector<File> files;
    Progress progress;
    Bookmarks bookmarks;
    bool viewingMarks=false,markError=false;
    Mark currentMark() const {
        auto folder=levels.back().path.lexically_relative(levels.front().path);
        return {folder=="."?"":folder.string(),title,index+1};
    }
    void drawBookmarks(){
        bookmarks.draw(p,W,H);
        screen.present(false);
    }
    unique_ptr<Book> book;
    shared_ptr<const Page> page;
    int index=0,turns=0,interval=0;
    bool menu=false,quit=false;
    string notice,title,clockText,battery;
    bool prompt=false;
    string upcoming,problem;
    void showMenu(){
        markError=false;
        time_t now=time(nullptr);
        tm local{};
        char hhmm[6]{};
        clockText=localtime_r(&now,&local)&&strftime(hhmm,sizeof hhmm,"%H:%M",&local)?hhmm:"--:--";
        battery=readBattery();
        menu=true;
    }
    Level& here(){return levels.back();}
    // Integer tenths keep the slider and the saved value in sync.
    static constexpr array<int,8> presets{8,10,15,20,40,60,100,500};
    static constexpr int contrastHeight=132, bottomHeight=272+contrastHeight;
    int contrast=20;
    bool saved=true,refreshSaved=true;
    array<uint16_t,256> tones{};
    static string numeric(int value){
        return to_string(value/10)+"."+to_string(value%10);
    }
    void updateTones(){
        for(int i=0;i<256;++i){
            unsigned y=contrast==10?i:unsigned(255.f*powf(i/255.f,contrast/10.f));
            tones[i]=gray(y);
        }
    }
    void copyPage(int start,int count){
        const auto* src=page->pixels.data()+start;
        auto* dst=screen.pixels+start;
        for(int i=0;i<count;++i) dst[i]=tones[src[i]];
    }
    int stepWidth() const {return (W-620)/8;}
    void contrastBar(){
        int y=CONTROL-contrastHeight,step=stepWidth(),end=500+8*step;
        p.rect(0,y,W,contrastHeight,255);
        p.rect(M,y,W-2*M,2);
        p.text("Contrast",M,y+80,37,Paint::Bold);
        p.text(numeric(contrast),373,y+80,37,Paint::Bold,112,Paint::Right);
        if(!saved)p.text("Not saved",M,y+114,24);
        p.rect(430,y+64,38,5,contrast==8?175:0);
        for(int i=0;i<8;i++){
            int x=500+i*step;
            if(contrast>=presets[i]) p.rect(x+4,y+34,step-8,25);
            else p.outline(x+4,y+34,step-8,25,2);
            string label=presets[i]>=100?to_string(presets[i]/10):numeric(presets[i]);
            p.text(label,x+step/2,y+99,28,contrast==presets[i]?Paint::Bold:0,step-4,Paint::Center);
        }
        int ink=contrast==500?175:0;
        p.rect(end+28,y+64,39,5,ink);
        p.rect(end+45,y+47,5,39,ink);
    }
    void changeContrast(int x){
        const int step=stepWidth(),end=500+8*step;
        if(x<396||x>=end+108)return;
        int n=x<500?contrast-1:x>=end?contrast+1:presets[(x-500)/step];
        n=clamp(n,8,500);
        if(n==contrast&&saved)return;
        contrast=n;
        updateTones();
        saved=replaceFile("contrast.txt",[&](FILE* out){
            return fprintf(out,"%s\n",numeric(contrast).c_str())>0;
        });
        if(book)drawPage(false);
        else {
            contrastBar();
            screen.present(false,CONTROL-contrastHeight,contrastHeight);
        }
    }
    void controls(){
        const int right=W-PanelW;
        p.rect(0,CONTROL,W,H-CONTROL,255);
        p.rect(M,CONTROL,W-2*M,2,0);
        p.text("Full refresh",M,H-52,37,Paint::Bold);
        if(!refreshSaved)p.text("Not saved",M,H-18,24);
        if(interval)p.text("every",right+790,H-52,34,0,180,Paint::Right);
        p.rect(right+875,H-68,39,5,interval==0?175:0);
        p.text(interval?to_string(interval):"OFF",right+1010,H-51,43,Paint::Bold,100,Paint::Center);
        int color=interval==30?175:0;
        p.rect(right+1108,H-68,39,5,color);p.rect(right+1125,H-85,5,39,color);
        if(interval)p.text(interval==1?"page":"pages",W-M,H-52,34,0,140,Paint::Right);
    }
    void changeInterval(int x){
        x-=W-PanelW;
        if(!((x>=830&&x<960)||(x>=1060&&x<1195)))return;
        int n=clamp(interval+(x<960?-1:1),0,30);
        if(n==interval&&refreshSaved)return;
        interval=n;turns=0;
        refreshSaved=replaceFile("refresh.txt",[&](FILE* out){
            return fprintf(out,"%d\n",interval)>0;
        });
        controls();
        screen.present(false,CONTROL,H-CONTROL);
    }
    void list(){
        screen.setMode(Screen::UI);
        p.rect(0,0,W,H,255);
        p.logo(M,59,75);
        p.text("Koma",164,123,72,Paint::Serif);
        p.text("v0.9.1",422,121,32,Paint::Regular,200,Paint::Left,CountInk);
        p.ribbon(W-557,97,false,16);
        p.text("Bookmarks",W-510,111,36);
        p.rect(W-241,73,2,49,150);
        p.text("Exit",W-125,111,36,0,300,Paint::Right);
        for(int i=-15;i<=15;i++){
            p.rect(W-83+i,97+i,6,6);p.rect(W-83-i,97+i,6,6);
        }
        bool root=levels.size()==1;
        if(!root) p.arrow(85,232,-1,22);
        p.text(root?"Manga":here().path.filename().string(),root?M:148,250,51,Paint::Bold,1080);
        p.text(to_string(files.size()),W-M,249,36,0,160,Paint::Right,CountInk);
        p.rect(M,TOP-4,W-2*M,4);
        for(int r=0;r<ROWS&&here().offset+r<int(files.size());++r){
            auto& f=files[here().offset+r];
            int y=TOP+r*ROW+ROW/2;
            if(f.dir){
                p.rect(74,y-20,34,12);p.rect(74,y-13,66,38);
                if(f.count.empty())f.count=countVolumes(here().path/f.name);
                p.text(f.count,W-145,y+13,36,0,180,Paint::Right,CountInk);
                p.arrow(W-85,y,1);
            } else {
                if(progress.isRead(here().path/f.name))
                    p.text("✓",W-85,y+14,44,Paint::Bold,60,Paint::Center,CountInk);
                p.outline(74,y-25,65,50);
                p.text("CBZ",107,y+8,22,Paint::Bold,59,Paint::Center);
            }
            p.text(f.dir?f.name:f.name.substr(0,f.name.size()-4),181,y+14,41,
                   f.dir?Paint::Bold:Paint::Regular,W-(f.dir?528:310));
            p.rect(M,y+ROW/2-1,W-2*M,2,175);
        }
        if(files.empty()){
            p.text("No manga here yet",W/2,H/2-66,48,Paint::Bold,W-140,Paint::Center);
            p.text("Add folders or .cbz files to",W/2,H/2+17,36,0,W-140,Paint::Center);
            p.text(here().path.string(),W/2,H/2+83,36,Paint::Bold,W-140,Paint::Center);
        }
        if(here().offset>0){p.arrow(90,H-202-contrastHeight,-1);p.text("Back",131,H-189-contrastHeight,35);}
        if(here().offset+ROWS<int(files.size())){
            p.text("Next",W-132,H-189-contrastHeight,35,0,230,Paint::Right);p.arrow(W-90,H-202-contrastHeight,1);
        }
        if(!notice.empty()){
            p.rect(0,FOOT,W,CONTROL-contrastHeight-FOOT,0);
            p.text(notice,W/2,H-189-contrastHeight,34,Paint::Bold,W-110,Paint::Center,255,0);
        } else {
            auto total=max(1,(int(files.size())+ROWS-1)/ROWS);
            p.text(to_string(here().offset/ROWS+1)+" / "+to_string(total),W/2,H-189-contrastHeight,36,0,300,Paint::Center);
        }
        contrastBar();controls();screen.present(false);
    }
    void load(){
        files.clear();notice.clear();
        error_code ec;
        fs::directory_iterator it(here().path,ec);
        for(;!ec&&it!=fs::directory_iterator();it.increment(ec)){
            string name=it->path().filename().string();
            if(name.empty()||name[0]=='.')continue;
            error_code err;
            auto status=it->symlink_status(err);
            if(err)continue;
            bool dir=fs::is_directory(status);
            if(dir||(fs::is_regular_file(status)&&suffix(name)==".cbz"))
                files.push_back({name,dir,{}});
        }
        if(ec)notice="Cannot read folder";
        sort(files.begin(),files.end(),[](auto& a,auto& b){
            return a.dir!=b.dir?a.dir:natural(a.name,b.name);
        });
        if(here().offset>=int(files.size()))here().offset=0;
    }
    void readingHeader(){
        p.rect(0,0,W,162,255);
        p.arrow(79,81,-1,18);
        p.text("Files",125,95,39,Paint::Bold);
        p.text(markError?"Bookmark not saved":title,W/2-80,94,34,0,W-790,Paint::Center,58);
        p.text(clockText,W-347,94,35,Paint::Bold,146,Paint::Right);
        p.rect(W-321,58,2,43,145);
        p.text(battery,W-186,94,35,Paint::Regular,126,Paint::Right);
        p.ribbon(W-86,81,bookmarks.contains(currentMark()));
        p.rect(0,159,W,3);
    }
    void drawPage(bool full,bool overlay=false){
        const int header=162, footer=H-bottomHeight;
        // For menu toggles the middle of the framebuffer stays intact.
        if(!menu||!overlay){
            if(page->pixels.empty()){
                if(overlay){
                    p.rect(0,0,W,header,255);
                    p.rect(0,footer,W,H-footer,255);
                } else p.rect(0,0,W,H,255);
                p.text(page->error,W/2,H/2-46,41,Paint::Bold,W-100,Paint::Center);
                p.text("Tap either side to turn the page",W/2,H/2+34,35,0,W-110,Paint::Center);
            } else if(overlay){
                copyPage(0,W*header);
                copyPage(W*footer,W*(H-footer));
            } else {
                copyPage(0,W*H);
            }
        }
        string number=to_string(index+1)+" / "+to_string(book->count());
        if(menu){
            readingHeader();
            p.rect(0,footer,W,140,255);
            p.rect(0,footer,W,3);
            p.arrow(83,H-202-contrastHeight,-1);
            p.text("Next",127,H-189-contrastHeight,34);
            p.text(number,W/2,H-189-contrastHeight,37,Paint::Bold,400,Paint::Center);
            p.text("Previous",W-129,H-189-contrastHeight,34,0,370,Paint::Right);
            p.arrow(W-83,H-202-contrastHeight,1);
            contrastBar();controls();
        }else if(prompt){
            const int y=H-256;
            p.rect(0,y,W,256,255);
            p.rect(0,y,W,3);
            p.text(!problem.empty()?problem:upcoming.empty()?"End of folder":"Open next volume?",
                   W/2,y+60,36,Paint::Bold,W-100,Paint::Center);
            p.text(upcoming.empty()?title:upcoming,W/2,y+121,38,Paint::Regular,W-120,Paint::Center);
            p.rect(M,y+152,W-2*M,2,160);
            p.arrow(85,y+201,-1);
            p.text(!problem.empty()?"Files":upcoming.empty()?"Back to files":"Open",128,y+215,36,Paint::Bold);
            p.text(number,W/2,y+215,32,0,330,Paint::Center,65);
            p.text("Stay",W-128,y+215,36,0,300,Paint::Right);
            p.arrow(W-85,y+201,1);
        }else p.text(number,W/2,H-15,32,0,W,Paint::Center,44);
        if(overlay){
            screen.present(false,0,header);
            screen.present(false,footer,H-footer);
        }else screen.present(full);
    }
    void rotate(int angle){
        wide=angle==1||angle==2;
        Size size(wide);
        W=size.w;H=size.h;
        ROWS=wide?7:10;
        ROW=wide?100:117;
        FOOT=TOP+ROWS*ROW;
        CONTROL=H-132;
        p.bind(screen.pixels,W,H);
        for(auto& level:levels) level.offset=level.offset/ROWS*ROWS;
        if(viewingMarks){
            bookmarks.resize(W,H);
            drawBookmarks();
        }else if(book){
            page=book->get(index,wide);
            drawPage(false);
        }else list();
    }
    void checkLastPage(){
        if(index+1==book->count()&&page->error.empty())
            progress.markRead(here().path/title);
    }
    void filesView(){
        bool stored=progress.save(book->identity(),index);
        page.reset();book.reset();menu=prompt=false;load();
        if(!stored)notice="Could not save reading progress";
        list();
    }
    void open(string name){
        // Keep the current volume available until its successor is ready.
        try {
            auto candidate=make_unique<Book>((here().path/name).string());
            if(book&&!progress.save(book->identity(),index))
                throw runtime_error("Could not save reading progress");
            int pos=progress.resume(candidate->identity(),candidate->count());
            auto first=candidate->get(pos,wide);
            if(book&&!first->error.empty())throw runtime_error(first->error);
            title=move(name);
            book=move(candidate);
            page=move(first);
            index=pos;turns=0;menu=prompt=false;
            checkLastPage();
            auto it=find_if(files.begin(),files.end(),[&](const File& f){return !f.dir&&f.name==title;});
            if(it!=files.end())here().offset=int(it-files.begin())/ROWS*ROWS;
        }catch(const exception& e){
            if(book){problem=e.what();drawPage(false,true);}
            else{notice=e.what();list();}
            return;
        }
        screen.setMode(Screen::Content);
        drawPage(interval>0);
    }
    void askNext(){
        upcoming.clear();problem.clear();
        for(const auto& f:files){
            if(!f.dir&&natural(title,f.name)){upcoming=f.name;break;}
        }
        prompt=true;menu=false;
        drawPage(false,true);
    }
    void turn(int by){
        if(prompt){
            if(by>0){
                if(upcoming.empty()||!problem.empty())filesView();
                else open(upcoming);
            }else{prompt=false;drawPage(false,true);}
            return;
        }
        int next=index+by;
        if(next>=book->count()){askNext();return;}
        if(next<0)return;
        menu=false;index=next;
        page=book->get(index,wide);
        checkLastPage();
        bool full=interval>0&&++turns>=interval;
        if(full)turns=0;
        drawPage(full);
    }
    void scroll(int by){
        if(viewingMarks){bookmarks.scroll(by);drawBookmarks();return;}
        int n=here().offset+ROWS*by;
        if(n<0||n>=int(files.size()))return;
        here().offset=n;notice.clear();list();
    }
    void tap(int x,int y){
        if(viewingMarks){
            viewingMarks=bookmarks.tap(x,y,W,H);
            if(viewingMarks)drawBookmarks();
            else list();
            return;
        }
        if((!book||menu)&&y>=CONTROL-contrastHeight&&y<CONTROL){
            changeContrast(x);
            return;
        }
        if(book){
            if(prompt){
                if(x<W*2/5)turn(1);
                else if(x>W*3/5)turn(-1);
                else {prompt=false;showMenu();drawPage(false,true);}
            }else if(menu&&y<162&&x<315){
                filesView();
            }else if(menu&&y<162&&x>=W-165){
                markError=!bookmarks.toggle(currentMark());
                readingHeader();
                screen.present(false,0,162);
            } else if(menu&&y>=CONTROL) changeInterval(x);
            else if(menu&&y<H-bottomHeight){menu=false;drawPage(false,true);}
            else if(x<W*2/5)turn(1);
            else if(x>W*3/5)turn(-1);
            else {if(menu)menu=false;else showMenu();drawPage(false,true);}
            return;
        }
        if(y>=CONTROL){changeInterval(x);return;}
        if(!notice.empty()&&y>=FOOT){load();list();return;}
        notice.clear();
        if(y<165){
            if(x>W-241)quit=true;
            else if(x>=W-620&&x<W-255){
                viewingMarks=true;
                bookmarks.show(W,H);
                drawBookmarks();
            }
            return;
        }
        if(y<TOP){
            if(levels.size()>1){levels.pop_back();load();list();}
            return;
        }
        if(y>=FOOT){
            if(x<430)scroll(-1);
            if(x>W-430)scroll(1);
            return;
        }
        int i=here().offset+(y-TOP)/ROW;
        if(i>=int(files.size()))return;
        auto& f=files[i];
        if(f.dir){levels.push_back({here().path/f.name});load();list();}
        else open(f.name);
    }
public:
    void run(){
        // The test harness supplies a temporary library.
        const char* testPath=std::getenv("KOMA_TEST_LIBRARY");
        levels.push_back({testPath&&*testPath?testPath:"/home/root/manga"});
        int n;
        if(ifstream("refresh.txt")>>n)interval=clamp(n,0,30);
        float gamma;
        if(ifstream("contrast.txt")>>gamma && gamma>=0.8f && gamma<=50.f)
            contrast=int(lround(gamma*10));
        updateTones();
        load();list();
        set<int> fingers;
        bool cancel=false;
        Event e{},start{};
        auto lastTouch=chrono::steady_clock::now();
        while(!quit&&screen.next(e)){
            if(e.kind==Screen::Orientation){
                fingers.clear();cancel=true;
                rotate(e.x);
                continue;
            }
            auto now=chrono::steady_clock::now();
            // Recover on the next press after an abandoned touch sequence.
            if(e.kind==16&&now-lastTouch>chrono::seconds(2))fingers.clear();
            lastTouch=now;
            if(e.kind==16){
                if(fingers.empty()){start=e;cancel=false;}
                else cancel=true;
                fingers.insert(e.id);
            }
            if(e.kind!=17||!fingers.erase(e.id)||cancel||!fingers.empty())continue;
            int dx=e.x-start.x,dy=e.y-start.y;
            if(abs(dx)<55&&abs(dy)<55)tap(start.x,start.y);
            else if(book&&abs(dx)>115&&abs(dx)>abs(dy))turn(dx>0?1:-1);
            else if(!book&&abs(dy)>130&&abs(dy)>abs(dx)&&start.y>110)scroll(dy<0?1:-1);
        }
        if(book&&!progress.save(book->identity(),index))
            std::cerr<<"Koma: could not save reading progress\n";
    }
};

int main(){
    try {Koma app;app.run();return 0;}
    catch(const exception& e){
        cerr<<"Koma: "<<e.what()<<endl;
        ofstream("last-error.txt")<<e.what()<<'\n';return 1;
    }
}
