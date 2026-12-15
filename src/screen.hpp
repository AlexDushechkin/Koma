#pragma once
#include "book.hpp"
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <poll.h>

// AppLoad QTFB protocol, v0.6.0 src/qtfb/common.h, Linux LP64.
struct Event { int kind,id,x,y,pressure; };
class Screen {
    struct Request { uint32_t type; int args[5]; };
    struct Reply {
        uint8_t type;
        union {struct {int key; size_t length;} init; Event event; struct {int reason,value;} state;};
    };
    static_assert(sizeof(Request)==24 && sizeof(Reply)==32 && offsetof(Reply,event)==8);
    int socketfd=-1;
    static constexpr size_t length=PanelW*PanelH*2;
    uint16_t* panel=nullptr;
    Frame canvas;
    int rotation=0;
    void sendPacket(Request r){
        if(send(socketfd,&r,sizeof r,MSG_NOSIGNAL)!=sizeof r)
            throw std::runtime_error("QTFB disconnected");
    }
    bool connectFormat(int key,int format){
        sockaddr_un a{};
        a.sun_family=AF_UNIX;
        strcpy(a.sun_path,"/tmp/qtfb.sock");
        socketfd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
        if(socketfd<0||connect(socketfd,(sockaddr*)&a,sizeof a)<0)
            throw std::runtime_error("Cannot connect to AppLoad QTFB");
        sendPacket({0,{key,format}});
        Reply reply{};
        auto n=recv(socketfd,&reply,sizeof reply,0);
        if(n<=0){close(socketfd);socketfd=-1;return false;}
        if(n!=sizeof reply||reply.type!=0||reply.init.length!=length)
            throw std::runtime_error("Incompatible QTFB response");
        auto name="/qtfb_"+std::to_string(reply.init.key);
        int fd=shm_open(name.c_str(),O_RDWR,0);
        struct stat st{};
        if(fd<0||fstat(fd,&st)!=0||st.st_size!=off_t(length))
            throw std::runtime_error("Invalid shared framebuffer");
        auto mem=mmap(nullptr,length,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        close(fd);
        if(mem==MAP_FAILED) throw std::runtime_error("Cannot map QTFB buffer");
        pixels=panel=static_cast<uint16_t*>(mem);
        return true;
    }
public:
    uint16_t *pixels=nullptr;
    int stopfd=-1;
    Screen(){
        // AppLoad uses SIGTERM for external close. Handle it on the UI
        // thread, outside any signal handler, before the worker is destroyed.
        sigset_t mask;
        sigemptyset(&mask);
        sigaddset(&mask,SIGTERM);
        stopfd=signalfd(-1,&mask,SFD_CLOEXEC);
        if(stopfd>=0&&sigprocmask(SIG_BLOCK,&mask,nullptr)<0){
            close(stopfd);stopfd=-1;
        }
        auto key=getenv("QTFB_KEY");
        if(!key||!*key) throw std::runtime_error("Launch Koma from AppLoad");
        int id=std::stoi(key);
        if(!connectFormat(id,9)&&!connectFormat(id,0))
            throw std::runtime_error("No supported 1404x1872 RGB565 format");
    }
    // QTFB starts in UI. AppLoad 0.6.0 pauses on every mode request.
    enum Mode { Content=3, UI=4 };
private:
    Mode mode=UI;
public:
    void setMode(Mode next){
        if(mode==next)return;
        sendPacket({5,{next}});
        mode=next;
    }
    ~Screen(){
        if(stopfd>=0)close(stopfd);
        munmap(panel,length);
        Request bye{3,{}};
        send(socketfd,&bye,sizeof bye,MSG_NOSIGNAL);
        close(socketfd);
    }
    static constexpr int Orientation=-1;
    bool next(Event& event){
        for(;;){
            pollfd fds[]={{socketfd,POLLIN,0},{stopfd,POLLIN,0}};
            int rc=poll(fds,2,-1);
            if(rc<0&&errno==EINTR)continue;
            if(rc<0||fds[1].revents||!(fds[0].revents&POLLIN))return false;
            Reply r{};
            auto n=recv(socketfd,&r,sizeof r,0);
            if(n<0&&errno==EINTR) continue;
            if(n!=sizeof r||r.type==3) return false;
            if((r.type==7||r.type==8)&&r.state.reason==0){
                int v=r.state.value;
                if(v<0||v>3||v==rotation) continue;
                rotation=v;
                if(rotation && canvas.empty()) canvas.resize(PanelW*PanelH);
                pixels=rotation?canvas.data():panel;
                event={Orientation,0,v,0,0};
                return true;
            }
            if(r.type==4){
                event=r.event;
                int x=event.x,y=event.y;
                // QTFB supplies touch coordinates in the physical framebuffer.
                if(rotation==1){event.x=y;event.y=PanelW-1-x;}
                if(rotation==2){event.x=PanelH-1-y;event.y=x;}
                if(rotation==3){event.x=PanelW-1-x;event.y=PanelH-1-y;}
                return true;
            }
        }
    }
    void present(bool full,int y=0,int height=0){
        if(!height)height=(rotation==1||rotation==2)?PanelW:PanelH;
        int left=0,top=y,w=PanelW,h=height;
        if(rotation==3){
            top=PanelH-y-height;
            std::reverse_copy(pixels+y*PanelW,pixels+(y+height)*PanelW,panel+top*PanelW);
        }else if(rotation){
            // Counter-rotate into the fixed QTFB buffer. Tile the transpose
            // so that writing a landscape frame stays cache friendly.
            left=rotation==1?PanelW-y-height:y;
            top=0;w=height;h=PanelH;
            for(int i=y;i<y+height;i+=32){
                const int end=std::min(i+32,y+height);
                for(int x=0;x<PanelH;++x){
                    auto dst=panel+(rotation==1?x:PanelH-1-x)*PanelW;
                    for(int j=i;j<end;++j)
                        dst[rotation==1?PanelW-1-j:j]=pixels[j*PanelH+x];
                }
            }
        }
        sendPacket({1,{1,left,top,w,h}});
        if(full) sendPacket({6,{}});
    }
};
