#pragma once
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

// Keep the temporary file in the same directory as the destination.
template<class Write>
bool replaceFile(const char* path,Write write){
    char tmp[]=".koma.XXXXXX";
    int fd=mkstemp(tmp);
    if(fd<0)return false;
    FILE* out=fdopen(fd,"w");
    if(!out){close(fd);unlink(tmp);return false;}
    bool ok=false;
    try {
        ok=write(out)&&fflush(out)==0&&fsync(fd)==0;
    } catch(...){
        fclose(out);unlink(tmp);throw;
    }
    if(fclose(out)!=0)ok=false;
    if(!ok||rename(tmp,path)!=0){unlink(tmp);return false;}
    return true;
}
