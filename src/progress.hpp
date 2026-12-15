#pragma once
#include "storage.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <inttypes.h>
#include <map>
#include <set>
#include <filesystem>
#include <unistd.h>

// One application-wide index. Page numbers on disk are one-based.
class Progress {
    std::map<uint64_t,int> positions;
    // Check visible rows without opening and indexing every CBZ.
    std::set<uint64_t> finished;
    bool dirty=false;
    static uint64_t fileKey(const std::filesystem::path& path){
        std::error_code ec;
        auto size=std::filesystem::file_size(path,ec);
        if(ec)return 0;
        uint64_t hash=14695981039346656037ULL;
        for(unsigned char c:path.native())hash=(hash^c)*1099511628211ULL;
        return hash^size;
    }
    bool writable=true;
public:
    Progress(){
        FILE* file=std::fopen("progress.dat","r");
        if(!file){writable=errno==ENOENT;return;}
        char line[128];
        while(std::fgets(line,sizeof line,file)){
            uint64_t key=0;
            int number=0;
            char tail;
            if(std::sscanf(line,"%16" SCNx64 " %6d %c",&key,&number,&tail)==2 &&
               number>=1 && number<=50000)
                positions[key]=number;
            else if(std::sscanf(line,"read %16" SCNx64 " %c",&key,&tail)==1 && key)
                finished.insert(key);
        }
        writable=!std::ferror(file);
        std::fclose(file);
    }
    bool isRead(const std::filesystem::path& path) const {
        return !finished.empty()&&finished.count(fileKey(path));
    }
    void markRead(const std::filesystem::path& path){
        auto key=fileKey(path);
        if(key&&finished.insert(key).second)dirty=true;
    }
    int resume(uint64_t key,int count) const {
        auto it=positions.find(key);
        if(it==positions.end()||it->second>count)return 0;
        return it->second-1;
    }
    bool save(uint64_t key,int index){
        if(!writable)return false;
        auto it=positions.find(key);
        if(!dirty&&it!=positions.end()&&it->second==index+1)return true;

        // Replace the previous file only once all records are safely written.
        if(!replaceFile("progress.dat",[&](FILE* out){
            for(auto [id,number]:positions){
                if(id!=key&&std::fprintf(out,"%016" PRIx64 " %d\n",id,number)<0){
                    return false;
                }
            }
            if(std::fprintf(out,"%016" PRIx64 " %d\n",key,index+1)<=0)return false;
            for(auto id:finished){
                if(std::fprintf(out,"read %016" PRIx64 "\n",id)<0)return false;
            }
            return true;
        }))return false;
        positions[key]=index+1;
        dirty=false;
        return true;
    }
};
