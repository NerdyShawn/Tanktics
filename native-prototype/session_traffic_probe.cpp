// Deterministic one-machine repro for the LAN teardown observed across two
// machines: two processes on 127.0.1 drive the shipped CoopLanSession past the
// handshake and keep pushing world snapshots at the shipped cadence, so the
// reliable-channel bookkeeping can be graded without any UI or network loss.
//
//   host : --host  [--bytes N] [--every MS] [--seconds S]
//   guest: --guest [--bytes N] [--every MS] [--seconds S]   TANKTICS_COOP_LAN_PEER=127.0.1
//
// Exit codes: 0 = both sides stayed connected for the whole window,
//             5 = the session tore (Lost/Failed) inside the window,
//             1 = window elapsed without reaching Ready, other = setup refused.
#include "coop-lan-session.h"
#include "coop-lan-discovery.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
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
    int seconds=40,bytes=65536,everyMs=500;
    for(int i=1;i<argc;++i){
        const std::string a(argv[i]);
        if(a=="--host")host=true;
        else if(a=="--guest")guest=true;
        else if(a=="--seconds"&&i+1<argc)seconds=std::stoi(argv[++i]);
        else if(a=="--bytes"&&i+1<argc)bytes=std::stoi(argv[++i]);
        else if(a=="--every"&&i+1<argc)everyMs=std::stoi(argv[++i]);
    }
    if(host==guest)return 2;
    if(bytes<64||bytes>int(CoopLanSession::MaxSnapshot))return 2;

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
        const std::size_t take=colon?std::size_t(colon-raw):std::strlen(raw);
        if(take==0||take>=sizeof ip)return 3;
        std::memcpy(ip,raw,take);
        uint16_t target=port;
        if(colon){const long v=std::strtol(colon+1,nullptr,10);if(v<1024||v>65535)return 3;target=uint16_t(v);}
        if(!session.connect(ip,target,content))return 4;
    }

    std::vector<uint8_t> payload(std::size_t(bytes), uint8_t(0));
    for(std::size_t i=0;i<payload.size();++i)payload[i]=uint8_t(i*31u+7u);

    const auto started=std::chrono::steady_clock::now();
    auto elapsedMs=[&]()mutable{
        return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count());
    };
    CoopLanSession::State last=CoopLanSession::State::Closed;
    long long sent=0,sentFailed=0,received=0;
    long long nextSend=0;
    int reliableEvery=4;   // mirrors the shipped forced/phase-change publishes
    while(elapsedMs()<static_cast<long long>(seconds)*1000){
        session.poll([&](CoopLanSession::Message type,const uint8_t*,std::size_t size,uint64_t){
            ++received;
        });
        const auto now=session.state();
        if(now!=last){
            std::printf("%+lldms %s\n",elapsedMs(),name(now));
            std::fflush(stdout);
            last=now;
        }
        if(last==CoopLanSession::State::Lost||last==CoopLanSession::State::Failed){
            std::printf("sent=%lld send-failures=%lld received=%lld\n",sent,sentFailed,received);
            std::fflush(stdout);
            return 5;
        }
        if(last==CoopLanSession::State::Ready&&elapsedMs()>=nextSend){
            if(host){
                const bool reliable=(sent%reliableEvery)==0;
                if(session.send(CoopLanSession::Message::Snapshot,payload.data(),payload.size(),reliable))++sent;
                else ++sentFailed;
            }else{
                // The shipped guest ships one control packet per input batch;
                // channel 0 makes every one of them a RELIABLE command the
                // foreign host must acknowledge.
                std::array<uint8_t,64> input{uint8_t(sent&0xffu)};
                if(session.send(CoopLanSession::Message::Input,input.data(),input.size()))++sent;
                else ++sentFailed;
            }
            nextSend+=everyMs;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::printf("end %+lldms %s sent=%lld send-failures=%lld received=%lld\n",
                elapsedMs(),name(session.state()),sent,sentFailed,received);
    std::fflush(stdout);
    return last==CoopLanSession::State::Ready?0:1;
}
