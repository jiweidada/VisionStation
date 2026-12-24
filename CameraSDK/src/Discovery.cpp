#include "Internal.hpp"
#include <array>

namespace sdk {
namespace {
struct Winsock {
    Winsock() {
        WSADATA w{};
        require(WSAStartup(MAKEWORD(2,2),&w)==0,VSC_IO_ERROR,"Cannot initialize Winsock");
    }
    ~Winsock() { WSACleanup(); }
};
struct Socket {
    SOCKET fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    ~Socket() { if (fd!=INVALID_SOCKET) closesocket(fd); }
};
}
bool sameDevice(const VscDeviceInfo& a,const VscDeviceInfo& b) {
    return !std::strcmp(a.serial,b.serial) && !std::strcmp(a.vendor,b.vendor) &&
           !std::strcmp(a.model,b.model) && !std::strcmp(a.address,b.address);
}

std::vector<VscDeviceInfo> discover(const char* address, uint32_t timeoutMs) {
    timeout(timeoutMs);
    Winsock winsock;
    Socket socket;
    require(socket.fd!=INVALID_SOCKET,VSC_IO_ERROR,"Cannot allocate GVCP discovery socket");
    bool directed=address && *address;
    sockaddr_in target{}, local{};
    target.sin_family=local.sin_family=AF_INET;
    target.sin_port=htons(3956);
    require(inet_pton(AF_INET,directed?address:"127.255.255.255",&target.sin_addr)==1,
            VSC_INVALID_ARGUMENT,"Expected a numeric IPv4 address");
    uint32_t ip=ntohl(target.sin_addr.s_addr);
    require(!directed || (ip!=0 && ip<0xe0000000u && ip!=0x7fffffffu),
            VSC_INVALID_ARGUMENT,"Expected a unicast device address");
    local.sin_addr.s_addr=htonl((ip>>24)==127 ? INADDR_LOOPBACK : INADDR_ANY);
    require(bind(socket.fd,reinterpret_cast<sockaddr*>(&local),sizeof local)==0,
            VSC_IO_ERROR,"Cannot bind discovery socket");
    if (!directed) {
        BOOL enable=TRUE;
        require(setsockopt(socket.fd,SOL_SOCKET,SO_BROADCAST,reinterpret_cast<char*>(&enable),
                           sizeof enable)==0,VSC_IO_ERROR,"Cannot enable loopback broadcast");
    }
    // GVCP DiscoveryCmd. Match the complete acknowledgement header, including the request ID.
    constexpr unsigned char request[]={0x42,1,0,2,0,0,0xff,0xff};
    constexpr unsigned char reply[]={0,0,0,3,0,248,0xff,0xff};
    require(sendto(socket.fd,reinterpret_cast<const char*>(request),sizeof request,0,
                   reinterpret_cast<sockaddr*>(&target),sizeof target)==sizeof request,
            VSC_IO_ERROR,"GVCP discovery send failed");
    const auto until=Clock::now()+Ms(timeoutMs);
    std::vector<VscDeviceInfo> result;
    for (;;) {
        auto us=std::chrono::duration_cast<std::chrono::microseconds>(until-Clock::now()).count();
        if (us<=0) break;
        timeval wait{long(us/1000000),long(us%1000000)};
        fd_set input;
        FD_ZERO(&input);
        FD_SET(socket.fd,&input);
        int rc=select(0,&input,nullptr,nullptr,&wait);
        require(rc!=SOCKET_ERROR,VSC_IO_ERROR,"GVCP discovery wait failed");
        if (!rc) break;
        sockaddr_in source{};
        int length=sizeof source;
        std::array<char,540> bytes{};
        int n=recvfrom(socket.fd,bytes.data(),int(bytes.size()),0,reinterpret_cast<sockaddr*>(&source),&length);
        if (n<0 && WSAGetLastError()==WSAECONNRESET) break;
        if (n!=256 || std::memcmp(bytes.data(),reply,sizeof reply) ||
            source.sin_port!=target.sin_port || std::memcmp(bytes.data()+44,&source.sin_addr,4)) continue;
        if (directed ? source.sin_addr.s_addr!=target.sin_addr.s_addr : (ntohl(source.sin_addr.s_addr)>>24)!=127)
            continue;
        VscDeviceInfo id{};
        if (!inet_ntop(AF_INET,&source.sin_addr,id.address,sizeof id.address)) continue;
        std::memcpy(id.vendor,bytes.data()+80,32);
        std::memcpy(id.model,bytes.data()+112,32);
        std::memcpy(id.serial,bytes.data()+224,16);
        if (!id.serial[0] || !id.model[0]) continue;
        if (std::none_of(result.begin(),result.end(),[&](auto& d){return sameDevice(id,d);}))
            result.push_back(id);
        if (directed) break;
    }
    std::sort(result.begin(),result.end(),[](auto& a,auto& b){return std::strcmp(a.address,b.address)<0;});
    return result;
}
}
