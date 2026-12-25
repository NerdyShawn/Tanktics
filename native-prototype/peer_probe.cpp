// Standalone LAN probe: exercises the shipped discovery wire format between two
// processes with no renderer and no input layer involved, so the transport can
// be graded across machines before any display stack is trusted.
// Roles: --host answers queries, --browse pings and lists what answers.
#include "coop-lan-discovery.h"
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

int main(int argc,char**argv){
    bool host=false,browse=false;
    int seconds=12;
    for(int i=1;i<argc;++i){
        const std::string arg(argv[i]);
        if(arg=="--host")host=true;
        else if(arg=="--browse")browse=true;
        else if(arg=="--seconds"&&i+1<argc)seconds=std::stoi(argv[++i]);
    }
    if(host==browse)return 2; // exactly one role, so a typo cannot probe nothing

    CoopLanSession::ContentId content{};
    for(std::size_t i=0;i<content.size();++i)content[i]=uint8_t(0x30+(i%7u));

    CoopLanDiscovery discovery;
    if(!discovery.start(content,host)){
        std::fprintf(stderr,"discovery start failed: ENet unavailable or TANKTICS_COOP_LAN_PEER malformed\n");
        return 3;
    }
    std::fprintf(stderr,"role=%s peer_requested=%d\n",host?"host":"browse",int(discovery.peerRequested()));

    const auto started=std::chrono::steady_clock::now();
    bool reported=false;
    while(std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count()<double(seconds)){
        if(host){
            discovery.advertise(3,CoopLanDiscovery::Port,true,"PeerProbeSite",false,"");
        }else{
            discovery.scan();
            for(const auto& game:discovery.games()){
                if(!reported){
                    std::fprintf(stderr,"saw=%zu\n",discovery.games().size());
                    reported=true;
                }
                std::printf("peer ip=%s port=%u level=%u name=%s\n",game.ip.c_str(),
                            unsigned(game.address.port),unsigned(game.level),game.name.c_str());
            }
        }
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return reported?0:1;
}
