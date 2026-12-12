// Windows 11 x64 UCX manifest, Warsaw on PCI 00:14.0, USB ports 2/4.
// Consume headers in memory. Never print pointers or read payload buffers.
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <thread>
#pragma comment(lib,"advapi32.lib")
static_assert(sizeof(void*)==8);
static GUID ucx={0x36da592d,0xe43a,0x4e28,{0xaf,0x6f,0x4b,0xc5,0x7c,0x5a,0x11,0xe8}};
static wchar_t name[]=L"WinufsWarsawUCX";
static UINT64 controller,phone;
static std::map<UINT64,unsigned> pipes;
template<class T> T field(EVENT_RECORD* e,unsigned offset){
    T v;
    memcpy(&v,(BYTE*)e->UserData+offset,sizeof(v));
    return v;
}
static void WINAPI consume(EVENT_RECORD* e){
    auto& h=e->EventHeader;
    if(h.ProviderId!=ucx || !(h.Flags&EVENT_HEADER_FLAG_64_BIT_HEADER))return;
    unsigned id=h.EventDescriptor.Id,n=e->UserDataLength;
    if(h.EventDescriptor.Version && !(id==27 && h.EventDescriptor.Version==1))return;
    auto q=[&](unsigned off){return field<UINT64>(e,off);};
    auto d=[&](unsigned off){return field<DWORD>(e,off);};
    if((id==3||id==8)&&n>=24&&d(12)==0&&d(16)==20&&d(20)==0){
        controller=q(0);
        puts("controller matched");
    }else if((id==5||id==14)&&n>=40&&controller&&q(0)==controller&&
             d(28)==2&&d(32)==2&&d(36)==4){
        phone=q(16);
        pipes.clear();
        puts("device matched");
    }else if(phone&&(id==6||id==16)&&n>=31&&q(0)==phone){
        if((field<BYTE>(e,27)&3)!=2)return;
        unsigned ep=field<BYTE>(e,26);
        pipes[q(16)]=ep;
        printf("bulk %02x max=%u\n",ep,field<WORD>(e,28));
    }else if(phone&&id==15&&n>=24&&q(16)==phone){
        phone=0;
        pipes.clear();
        puts("removed");
    }else if(phone&&(id==26||id==27)&&n>=80&&q(8)==phone){
        auto it=pipes.find(q(16));
        if(it==pipes.end())return;
        printf("%llu %02x %s %08lx %lu\n",h.TimeStamp.QuadPart/10000ULL,
               it->second,id==26?"submit":"done",d(44),d(76));
    }
}
int wmain(int argc,wchar_t** argv){
    int seconds=argc==2?_wtoi(argv[1]):0;
    if(seconds<1||seconds>180)return 2;
    setvbuf(stdout,nullptr,_IONBF,0);
    struct {EVENT_TRACE_PROPERTIES props; wchar_t label[64];} s{};
    auto& p=s.props;
    p.Wnode.BufferSize=sizeof(s);
    p.Wnode.Flags=WNODE_FLAG_TRACED_GUID;
    p.Wnode.ClientContext=1;
    p.LoggerNameOffset=sizeof(p);
    p.LogFileMode=EVENT_TRACE_REAL_TIME_MODE;
    p.FlushTimer=1;
    TRACEHANDLE session;
    ULONG r=StartTraceW(&session,name,&p);
    if(r){printf("start %lu\n",r);return 1;}
    EVENT_TRACE_LOGFILEW log{};
    log.LoggerName=name;
    log.ProcessTraceMode=PROCESS_TRACE_MODE_EVENT_RECORD|PROCESS_TRACE_MODE_REAL_TIME;
    log.EventRecordCallback=consume;
    auto reader=OpenTraceW(&log);
    if(reader==INVALID_PROCESSTRACE_HANDLE)r=GetLastError();
    else {
        std::thread worker([&]{printf("reader %lu\n",ProcessTrace(&reader,1,nullptr,nullptr));});
        // Default, Rundown and HeadersBusTrace only.
        r=EnableTraceEx2(session,&ucx,EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                         TRACE_LEVEL_VERBOSE,0x8041,0,0,nullptr);
        if(!r)Sleep(seconds*1000);
        CloseTrace(reader);
        worker.join();
    }
    auto stop=ControlTraceW(session,name,&p,EVENT_TRACE_CONTROL_STOP);
    printf("enable %lu stop %lu lost %lu buffersLost %lu\n",r,stop,p.EventsLost,p.RealTimeBuffersLost);
    return r||stop||p.EventsLost||p.RealTimeBuffersLost;
}
