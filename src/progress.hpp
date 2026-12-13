#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <inttypes.h>
#include <map>
#include <unistd.h>

// One application-wide index. Page numbers on disk are one-based.
class Progress {
    std::map<uint64_t,int> positions;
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
        }
        writable=!std::ferror(file);
        std::fclose(file);
    }
    int resume(uint64_t key,int count) const {
        auto it=positions.find(key);
        if(it==positions.end()||it->second>count)return 0;
        return it->second-1;
    }
    bool save(uint64_t key,int index){
        if(!writable)return false;
        auto it=positions.find(key);
        if(it!=positions.end()&&it->second==index+1)return true;

        // Replace the previous file only once all records are safely written.
        char tmp[]="progress.XXXXXX";
        int fd=mkstemp(tmp);
        if(fd<0)return false;
        FILE* out=fdopen(fd,"w");
        if(!out){close(fd);unlink(tmp);return false;}
        bool ok=true;
        for(auto [id,number]:positions){
            if(id!=key&&std::fprintf(out,"%016" PRIx64 " %d\n",id,number)<0){
                ok=false;break;
            }
        }
        ok=ok&&std::fprintf(out,"%016" PRIx64 " %d\n",key,index+1)>0;
        ok=ok&&std::fflush(out)==0&&fsync(fd)==0;
        if(std::fclose(out)!=0)ok=false;
        if(!ok||std::rename(tmp,"progress.dat")!=0){unlink(tmp);return false;}
        positions[key]=index+1;
        return true;
    }
};
