// Pure-ENet exchange probe: two servers, each attaching a peer to the other's
// address, sending and receiving one tagged packet per second in BOTH
// directions. Nothing from the game is involved, so success here localises any
// later fault to the session state machine rather than the transport.
#include <enet/enet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <thread>

int main(int argc,char**argv){
    bool host=false,guest=false;
    int seconds=10;
    const char* peer=nullptr;
    for(int i=1;i<argc;++i){
        const char*a=argv[i];
        if(!strcmp(a,"--host"))host=true;
        else if(!strcmp(a,"--guest"))guest=true;
        else if(!strcmp(a,"--seconds")&&i+1<argc)seconds=atoi(argv[++i]);
        else if(!strcmp(a,"--peer"))peer=argv[++i];
    }
    if(host==guest)return 2;
    const enet_uint16 port=37776;
    // Mirror CoopLanSession's own ENet parameters so any divergence found here
    // is attributable to a specific one rather than to the whole layer.
    const size_t channels=7;                    // ReleaseHistoryChannelCount
    const enet_uint32 connectData=0x544b5031;   // PresentationConnectData 'TKP1'
    if(enet_initialize()!=0)return 3;
    ENetHost* server=nullptr;
    ENetPeer* link=nullptr;
    if(host){
        ENetAddress where{};where.host=ENET_HOST_ANY;where.port=port;
        server=enet_host_create(&where,1,channels,0,0);
        if(!server)return 3;
        server->maximumPacketSize=268u*1024u+6u;
        server->maximumWaitingData=2u*server->maximumPacketSize;
    }else{
        if(!peer){std::fprintf(stderr,"guest needs --peer\n");return 3;}
        server=enet_host_create(nullptr,1,channels,0,0);
        if(!server)return 3;
        server->maximumPacketSize=268u*1024u+6u;
        server->maximumWaitingData=2u*server->maximumPacketSize;
        ENetAddress target{};
        if(enet_address_set_host_ip(&target,peer)!=0)return 4;
        target.port=port;
        link=enet_host_connect(server,&target,channels,connectData);
        if(!link)return 4;
        enet_peer_timeout(link,16,3000,8000);
    }
    int sent=0,got=0;
    ENetPeer* incoming=nullptr;
    const auto started=std::chrono::steady_clock::now();
    while(std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count()<double(seconds)){
        if(link){
            ENetPacket* packet=enet_packet_create("TKT-ENET-HELLO",15,ENET_PACKET_FLAG_RELIABLE);
            if(packet){enet_peer_send(link,0,packet);++sent;}
        }
        if(incoming){
            ENetPacket* packet=enet_packet_create("TKT-ENET-WELCOME",16,ENET_PACKET_FLAG_RELIABLE);
            if(packet){enet_peer_send(incoming,0,packet);++sent;}
        }
        ENetEvent event{};
        for(int i=0;i<32;++i){
            const int result=enet_host_service(server,&event,0);
            if(result<=0)break;
            if(result<0){std::printf("service error\n");fflush(stdout);return 5;}
            if(event.type==ENET_EVENT_TYPE_CONNECT){
                incoming=event.peer;
                std::printf("connect\n");fflush(stdout);
            }else if(event.type==ENET_EVENT_TYPE_RECEIVE){
                ++got;
                std::printf("recv %.*s ch=%u reliable=%d\n",(int)event.packet->dataLength,
                            event.packet->data,(unsigned)event.channelID,
                            event.packet->flags&ENET_PACKET_FLAG_RELIABLE?1:0);
                fflush(stdout);
                enet_packet_destroy(event.packet);
            }else if(event.type==ENET_EVENT_TYPE_DISCONNECT){
                std::printf("disconnect\n");fflush(stdout);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    std::printf("sent=%d got=%d\n",sent,got);
    fflush(stdout);
    enet_host_destroy(server);
    enet_deinitialize();
    return got>0?0:1;
}
