#pragma once
#include "coop-lan-session.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

// One versioned request packet and one reply. Only matching, joinable hosts
// respond. The client uses the reply's source address, never a claimed address.
class CoopLanDiscovery {
public:
    static constexpr uint16_t Port=37777,CampaignPort=37776;
    struct Game {ENetAddress address{};uint8_t level=0;uint32_t seen=0;std::string ip,name;bool tough=false;std::string publicInvite;};
    CoopLanDiscovery()=default;
    CoopLanDiscovery(const CoopLanDiscovery&)=delete;
    CoopLanDiscovery& operator=(const CoopLanDiscovery&)=delete;
    ~CoopLanDiscovery(){close();}

    bool start(const CoopLanSession::ContentId& content,bool host,uint32_t bind=ENET_HOST_ANY){
        close();
        if(!CoopLanSession::available())return false;
        if(!parsePeer())return false;
        socket_=enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);
        if(socket_==ENET_SOCKET_NULL)return false;
        const ENetAddress local{bind,uint16_t(host?Port:0)};
        if(enet_socket_set_option(socket_,ENET_SOCKOPT_NONBLOCK,1)<0||
           (!host&&enet_socket_set_option(socket_,ENET_SOCKOPT_BROADCAST,1)<0)||
           enet_socket_bind(socket_,&local)<0){
            close();
            return false;
        }
        content_=content;
        return true;
    }

    void close(){
        if(socket_!=ENET_SOCKET_NULL)enet_socket_destroy(socket_);
        socket_=ENET_SOCKET_NULL;
        games_.clear();
        queried_=false;
    }

    void advertise(uint8_t level,uint16_t port,bool joinable,const std::string& name,bool tough=false,
                   const std::string& publicInvite={}){
        if(socket_==ENET_SOCKET_NULL)return;
        ENetAddress from{};
        std::array<uint8_t,64> packet{};
        for(int i=0;i<8;++i){
            const int count=read(from,packet);
            if(count<=0)break;
            const bool extended=count==int(QuerySize+1)&&packet[QuerySize]==1;
            if(!joinable||(!extended&&count!=int(QuerySize))||!std::equal(Query.begin(),Query.end(),packet.begin())||
               !std::equal(content_.begin(),content_.end(),packet.begin()+Query.size()))continue;
            std::array<uint8_t,32> reply{Reply[0],Reply[1],Reply[2],Reply[3],level,
                                        uint8_t(port),uint8_t(port>>8)};
            std::copy_n(name.begin(),std::min<size_t>(24,name.size()),reply.begin()+7);
            reply[31]=tough?1:0;
            if(extended&&publicInvite.size()<=24){
                std::array<uint8_t,56> tagged{};
                std::copy(reply.begin(),reply.end(),tagged.begin());
                std::copy(publicInvite.begin(),publicInvite.end(),tagged.begin()+32);
                send(from,tagged);
            }else send(from,reply);
        }
    }

    void scan(){
        if(socket_==ENET_SOCKET_NULL)return;
        const uint32_t now=enet_time_get();
        if(!queried_||uint32_t(now-lastQuery_)>=1000){
            std::array<uint8_t,QuerySize+1> query{};
            std::copy(Query.begin(),Query.end(),query.begin());
            std::copy(content_.begin(),content_.end(),query.begin()+Query.size());
            query.back()=1;
            std::array<ENetAddress,3> targets{{{ENET_HOST_BROADCAST,Port},{ENET_HOST_TO_NET_32(0x7f000001),Port},peer_}};
            const size_t targetCount=peerSet_?size_t(3):size_t(2);
            for(size_t index=0;index<targetCount;++index){
                send(targets[index],query,QuerySize);
                send(targets[index],query);
            }
            queried_=true;
            lastQuery_=now;
        }
        games_.erase(std::remove_if(games_.begin(),games_.end(),
            [&](const Game& game){return uint32_t(now-game.seen)>=3500;}),games_.end());
        ENetAddress from{};
        std::array<uint8_t,64> packet{};
        for(int i=0;i<16;++i){
            const auto count=read(from,packet);
            if(count<=0)break;
            if((count!=32&&count!=56)||from.port!=Port||!std::equal(Reply.begin(),Reply.end(),packet.begin())||
               packet[4]>=24||packet[31]>1)continue;
            const uint16_t port=uint16_t(packet[5]|(uint16_t(packet[6])<<8));
            if(!port)continue;
            auto found=std::find_if(games_.begin(),games_.end(),[&](const Game& game){
                return game.address.host==from.host&&game.address.port==port;
            });
            std::string name;
            for(size_t j=7;j<31&&packet[j];++j){if(packet[j]<32||packet[j]>126)break;name+=char(packet[j]);}
            if(name.empty())name="Tanktics Lobby";
            const bool tough=packet[31]!=0;
            std::string tag;
            if(count==56){
                for(size_t j=32;j<56&&packet[j];++j)tag+=char(packet[j]);
                if(!std::all_of(tag.begin(),tag.end(),[](unsigned char c){
                    return (c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z')||c=='-'||c=='_';
                }))continue;
            }
            if(found!=games_.end()){
                found->seen=now;found->level=packet[4];found->name=name;found->tough=tough;
                if(count==56)found->publicInvite=std::move(tag);
                continue;
            }
            if(games_.size()>=6)continue;
            char address[32]{};
            if(enet_address_get_host_ip(&from,address,sizeof address)!=0)continue;
            games_.push_back({{from.host,port},packet[4],now,address,name,tough,std::move(tag)});
        }
    }

    const std::vector<Game>& games()const{return games_;}
    bool peerRequested()const{return peerSet_;}

private:
    static constexpr std::array<uint8_t,4> Query{'T','K','Q',CoopLanSession::ProtocolVersion},
                                        Reply{'T','K','A',CoopLanSession::ProtocolVersion};
    static constexpr size_t QuerySize=36;

    // Optional explicit peer address so two machines that share a network but no
    // broadcast path can still name each other: TANKTICS_COOP_LAN_PEER=<dotted-quad>[:port].
    // A malformed value refuses the session outright rather than reading as an
    // empty lobby, because "nobody out there" and "the address you gave me was
    // garbage" must not collapse into the same answer.
    bool parsePeer(){
        peerSet_=false;
        peer_={ENET_HOST_ANY,0};
        const char* raw=std::getenv("TANKTICS_COOP_LAN_PEER");
        if(raw==nullptr||*raw=='\0')return true;
        std::string text(raw);
        uint32_t port=Port;
        const auto colon=text.find(':');
        if(colon!=std::string::npos){
            const std::string tail=text.substr(colon+1);
            text=text.substr(0,colon);
            if(tail.empty()||tail.size()>5)return failPeer();
            uint32_t value=0;
            for(const char digit:tail){
                if(digit<'0'||digit>'9')return failPeer();
                value=value*10u+uint32_t(digit-'0');
                if(value>65535u)return failPeer();
            }
            if(value<1024u||value>65535u)return failPeer();
            port=value;
        }
        if(text.empty())return failPeer();
        if(enet_address_set_host_ip(&peer_,text.c_str())!=0)return failPeer();
        if(peer_.host==0u||peer_.host==ENET_HOST_ANY||peer_.host==ENET_HOST_BROADCAST)return failPeer();
        peer_.port=uint16_t(port);
        peerSet_=true;
        return true;
    }

    bool failPeer()const{
        std::cerr<<"TANKTICS_COOP_LAN_PEER rejected: expected <dotted-quad>[:port], for example 10.0.0.7 or 10.0.0.7:37777"<<std::endl;
        return false;
    }

    ENetAddress peer_{};
    bool peerSet_=false;

    int read(ENetAddress& address,std::array<uint8_t,64>& packet){
        ENetBuffer buffer{};
        buffer.data=packet.data();buffer.dataLength=packet.size();
        return enet_socket_receive(socket_,&address,&buffer,1);
    }
    template<size_t Size>
    void send(const ENetAddress& address,std::array<uint8_t,Size>& packet,size_t length=Size){
        ENetBuffer buffer{};
        buffer.data=packet.data();buffer.dataLength=length;
        enet_socket_send(socket_,&address,&buffer,1);
    }
    ENetSocket socket_=ENET_SOCKET_NULL;
    CoopLanSession::ContentId content_{};
    std::vector<Game> games_;
    uint32_t lastQuery_=0;
    bool queried_=false;
};
