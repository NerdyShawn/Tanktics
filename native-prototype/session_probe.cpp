// Two-process LAN session probe: drives the shipped CoopLanSession handshake
// across machines with no UI involved, so Listening/Connecting/Handshake/Ready
// can be graded over the wire rather than inferred from the menu overlay.
#include "coop-lan-session.h"
#include "coop-lan-discovery.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <chrono>

static const char* name(CoopLanSession::State s){
    switch(s){
        case CoopLanSession::State::Listening:return "Listening";
        case CoopLanSession::State::Connecting:return "Connecting";
        case CoopLanSession::State::Handshake:return "Handshake";
        case CoopLanSession::State::Ready:return "Ready";
        case CoopLanSession::State::Lost:return "Lost";
        default:return "Closed/Failed";
    }
}

int main(int argc,char**argv){
    bool host=false,guest=false;
    int seconds=15;
    for(int i=1;i<argc;++i){
        const std::string a(argv[i]);
        if(a=="--host")host=true;
        else if(a=="--guest")guest=true;
        else if(a=="--seconds"&&i+1<argc)seconds=std::stoi(argv[++i]);
    }
    if(host==guest)return 2;

    CoopLanSession::ContentId content{};
    for(std::size_t i=0;i<content.size();++i)content[i]=uint8_t(0x30+(i%7u));

    CoopLanSession session;
    const uint16_t port=CoopLanDiscovery::CampaignPort;
    if(host){
        if(!session.listen(port,3,0xC0FFEEull,content))return 3;
    }else{
        const char* raw=std::getenv("TANKTICS_COOP_LAN_PEER");
        if(raw==nullptr||*raw=='\0'){std::fprintf(stderr,"guest needs TANKTICS_COOP_LAN_PEER\n");return 3;}
        char ip[64]{};
        const char* colon=strchr(raw,':');
        std::size_t take=colon?std::size_t(colon-raw):std::strlen(raw);
        if(take==0||take>=sizeof ip)return 3;
        std::memcpy(ip,raw,take);
        uint16_t target=port;
        if(colon){const long v=std::strtol(colon+1,nullptr,10);if(v<1024||v>65535)return 3;target=uint16_t(v);}
        if(!session.connect(ip,target,content))return 4;
    }

    CoopLanSession::State last=CoopLanSession::State::Closed;
    const auto started=std::chrono::steady_clock::now();
    while(std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count()<double(seconds)){
        session.poll([&](CoopLanSession::Message type,const uint8_t* data,size_t size,uint64_t generation){
            std::printf("msg=%u size=%zu gen=%llu\n",unsigned(type),size,(unsigned long long)generation);
            std::fflush(stdout);
        });
        const auto now=session.state();
        if(now!=last){
            std::printf("%+lldms %s\n",(long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count(),name(now));
            std::fflush(stdout);
            last=now;
        }
        if(last==CoopLanSession::State::Ready)return 0;
        if(last==CoopLanSession::State::Lost||last==CoopLanSession::State::Failed)return 5;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::printf("end %lldms %s\n",(long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count(),name(session.state()));
    std::fflush(stdout);
    return 1;
}
