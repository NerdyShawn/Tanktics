// LAN session probe driven through the shipped CoopLanLobby, i.e. the same
// host()/join()/poll() path the menu overlay takes, with no UI involved.
#include "coop-lan-lobby.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <string>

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

    CoopLanLobby lobby;
    const uint16_t port=CoopLanDiscovery::CampaignPort;
    if(host){
        if(!lobby.host(port,3,0xC0FFEEull,content,ENET_HOST_ANY,"PeerProbeSite"))return 3;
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
        if(!lobby.join(std::string(ip),target,content))return 4;
    }

    const auto started=std::chrono::steady_clock::now();
    bool reached=false;
    while(std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count()<double(seconds)){
        lobby.poll(enet_time_get());
        if(lobby.occupied()){
            std::printf("+%lldms ready\n",(long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now()-started).count());
            std::fflush(stdout);
            reached=true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if(!reached){
        std::printf("never ready after %lldms (level=%u wins=%u)\n",
            (long long)seconds*1000,unsigned(lobby.level()),unsigned(lobby.wins()));
        std::fflush(stdout);
        return 1;
    }
    return 0;
}
