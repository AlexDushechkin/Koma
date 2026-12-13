#include "bookmarks.hpp"
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unistd.h>

using namespace std;
namespace {
constexpr int margin=64,top=166,foot=140,groupH=106,fileH=78,rowH=94;
constexpr char path[]="bookmarks.dat";
string folderName(const Mark& m){return m.folder.empty()?"Manga (root)":m.folder;}
}

Bookmarks::Bookmarks(){
    ifstream in(path);
    if(!in){readable=errno==ENOENT;return;}
    Mark m;
    while(in>>ws && in.peek()!=EOF){
        if(!(in>>quoted(m.folder)>>quoted(m.file)>>m.page)||m.file.empty()||m.page<1||m.page>50000){
            readable=false;
            return;
        }
        marks.insert(m);
    }
    readable=!in.bad();
}

bool Bookmarks::store(Marks& next){
    if(!readable)return false;
    char tmp[]="bookmarks.XXXXXX";
    int fd=mkstemp(tmp);
    if(fd<0)return false;
    FILE* out=fdopen(fd,"w");
    if(!out){close(fd);unlink(tmp);return false;}
    bool ok=true;
    for(const auto& m:next){
        ostringstream record;
        record<<quoted(m.folder)<<' '<<quoted(m.file)<<' '<<m.page<<'\n';
        if(fputs(record.str().c_str(),out)<0){ok=false;break;}
    }
    ok=ok&&fflush(out)==0&&fsync(fd)==0;
    if(fclose(out)!=0)ok=false;
    if(!ok||rename(tmp,path)!=0){unlink(tmp);return false;}
    marks.swap(next);
    return true;
}

bool Bookmarks::toggle(const Mark& mark){
    auto next=marks;
    if(!next.erase(mark))next.insert(mark);
    return store(next);
}

void Bookmarks::show(int w,int h){
    edit=confirm=false;
    sheet=0;
    error.clear();
    layout(w,h);
}

// Keep headings with their numbers, repeating both after a page break.
void Bookmarks::layout(int w,int h){
    sheets.clear();
    sheets.emplace_back();
    int columns=(w-2*margin)/138;
    step=(w-2*margin)/columns;
    int y=top;
    for(auto it=marks.begin();it!=marks.end();){
        auto first=it;
        bool group=it==marks.begin()||prev(it)->folder!=it->folder;
        bool file=group||prev(it)->file!=it->file;
        if(y+group*groupH+file*fileH+rowH>h-foot){
            sheets.emplace_back();
            y=top;
            group=file=true;
        }
        int n=0;
        while(it!=marks.end()&&n<columns&&it->folder==first->folder&&it->file==first->file){
            ++n;++it;
        }
        sheets.back().push_back({first,y,n,group,file});
        y+=group*groupH+file*fileH+rowH;
    }
    sheet=min(sheet,int(sheets.size())-1);
    if(marks.empty())edit=false;
}

void Bookmarks::resize(int w,int h){
    if(marks.empty()){layout(w,h);return;}
    auto anchor=sheets[sheet].front().first;
    layout(w,h);
    sheet=0;
    while(sheet+1<int(sheets.size())&& !(*anchor<*sheets[sheet+1].front().first))++sheet;
}

void Bookmarks::scroll(int by){
    if(!confirm)sheet=clamp(sheet+by,0,int(sheets.size())-1);
    error.clear();
}

void Bookmarks::remove(int w,int h){
    auto next=marks;
    if(clearFolder){
        for(auto it=next.begin();it!=next.end();){
            if(it->folder==selected.folder)it=next.erase(it);
            else ++it;
        }
    }else next.erase(selected);
    if(store(next))layout(w,h);
    else error="Could not save bookmarks";
}

bool Bookmarks::tap(int x,int y,int w,int h){
    error.clear();
    if(confirm){
        if(y>=h/2+68&&y<h/2+218&&x>=margin&&x<w-margin){
            if(x>=w/2)remove(w,h);
            confirm=false;
        }
        return true;
    }
    if(y<top){
        if(x<315){sheets.clear();return false;}
        if(x>w-300&&!marks.empty()&&readable)edit=!edit;
    }else if(y>=h-foot){
        if(x<430)scroll(-1);
        if(x>w-430)scroll(1);
    }else if(edit){
        for(const auto& row:sheets[sheet]){
            int pages=row.y+row.folder*groupH+row.file*fileH;
            if(row.folder&&y>=row.y&&y<row.y+groupH&&x>w-250&&!row.first->folder.empty()){
                selected=*row.first;
                clearFolder=confirm=true;
                break;
            }
            if(y>=pages&&y<pages+rowH&&x>=margin&&x<margin+step*row.count){
                selected=*next(row.first,(x-margin)/step);
                clearFolder=false;
                confirm=true;
                break;
            }
        }
    }
    return true;
}

void Bookmarks::draw(Paint& p,int w,int h) const {
    p.rect(0,0,w,h,255);
    if(confirm){
        const int mid=h/2;
        p.ribbon(w/2,mid-300,true,31);
        p.text(clearFolder?"Clear all bookmarks in this folder?":"Remove bookmark on page "+to_string(selected.page)+"?",
               w/2,mid-139,45,Paint::Bold,w-120,Paint::Center);
        p.text(folderName(selected),w/2,mid-51,38,Paint::Bold,w-128,Paint::Center,0,255,true);
        p.text(clearFolder?"Other folders will keep their bookmarks.":selected.file,w/2,mid+15,34,0,w-128,Paint::Center,65,255,true);
        p.outline(margin,mid+68,w-2*margin,150);
        p.text("Cancel",w/4+margin/2,mid+159,40,Paint::Bold,w/2-140,Paint::Center);
        p.rect(w/2,mid+68,w/2-margin,150);
        p.text(clearFolder?"Clear folder":"Remove",w*3/4-margin/2,mid+159,40,Paint::Bold,w/2-140,Paint::Center,255,0);
        return;
    }
    p.arrow(79,81,-1,18);
    p.text("Files",125,95,39,Paint::Bold);
    p.text("Bookmarks",w/2,98,52,Paint::Bold,w-640,Paint::Center);
    if(!marks.empty()&&readable)p.text(edit?"Done":"Edit",w-margin,95,39,Paint::Bold,210,Paint::Right);
    p.rect(margin,top-4,w-2*margin,4);
    if(!readable||marks.empty()){
        p.text(readable?"No bookmarks yet":"Cannot read bookmarks.dat",w/2,h/2-55,46,Paint::Bold,w-128,Paint::Center);
        if(readable)p.text("Tap the ribbon in the reading menu to save a page.",w/2,h/2+25,36,0,w-128,Paint::Center,70);
        return;
    }
    for(const auto& row:sheets[sheet]){
        auto it=row.first;
        int y=row.y;
        if(row.folder){
            p.rect(margin,y,w-2*margin,groupH,232);
            bool clear=edit&&!it->folder.empty();
            p.text(folderName(*it),margin+24,y+69,44,Paint::Bold,w-2*margin-(clear?240:48),Paint::Left,0,232,true);
            if(clear)p.text("Clear",w-margin-24,y+66,35,Paint::Bold,180,Paint::Right,0,232);
            y+=groupH;
        }
        if(row.file){
            p.text(it->file,margin+24,y+55,36,0,w-2*margin-48,Paint::Left,60,255,true);
            y+=fileH;
        }
        for(int i=0;i<row.count;++i,++it){
            int x=margin+i*step;
            if(edit)p.outline(x+6,y+6,step-12,rowH-18,2);
            else if(i)p.rect(x,y+21,2,43,175);
            p.text(to_string(it->page),x+step/2,y+57,38,Paint::Bold,step-18,Paint::Center);
        }
        if(it==marks.end()||it->file!=row.first->file||it->folder!=row.first->folder)
            p.rect(margin,y+rowH-2,w-2*margin,2,170);
    }
    p.rect(margin,h-foot,w-2*margin,3);
    if(sheet){p.arrow(90,h-70,-1);p.text("Back",131,h-57,35);}
    if(sheet+1<int(sheets.size())){
        p.text("Next",w-132,h-57,35,0,230,Paint::Right);p.arrow(w-90,h-70,1);
    }
    string label=to_string(sheet+1)+" / "+to_string(sheets.size());
    if(!error.empty())label=error;
    else if(edit)label="Tap a number to remove";
    p.text(label,w/2,h-57,35,0,w-650,Paint::Center);
}
