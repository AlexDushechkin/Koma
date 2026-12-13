#pragma once
#include "paint.hpp"
#include <set>

struct Mark {
    std::string folder,file;
    int page=0;
    bool operator<(const Mark& other) const {
        if(folder!=other.folder)return natural(folder,other.folder);
        if(file!=other.file)return natural(file,other.file);
        return page<other.page;
    }
};

// The list never opens a CBZ or changes reading progress.
class Bookmarks {
    using Marks=std::set<Mark>;
    Marks marks;
    bool readable=true;
    bool store(Marks& next);
    struct Row {
        Marks::const_iterator first;
        int y,count;
        bool folder,file;
    };
    std::vector<std::vector<Row>> sheets;
    int sheet=0,step=0;
    bool edit=false,confirm=false,clearFolder=false;
    Mark selected;
    std::string error;
    void layout(int w,int h);
    void remove(int w,int h);
public:
    Bookmarks();
    bool contains(const Mark& mark) const {return marks.count(mark);}
    bool toggle(const Mark& mark);
    void show(int w,int h);
    void resize(int w,int h);
    void draw(Paint& p,int w,int h) const;
    bool tap(int x,int y,int w,int h);
    void scroll(int by);
};
