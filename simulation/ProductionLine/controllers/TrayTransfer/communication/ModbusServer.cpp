#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include "ModbusServer.h"
#include <chrono>
#include <stdexcept>

namespace {
uint16_t word(const uint8_t *p) { return uint16_t(p[0] << 8 | p[1]); }
void put(uint8_t *p, uint16_t n) { p[0] = uint8_t(n >> 8); p[1] = uint8_t(n); }

// MBAP 中保留事务号。支持读保持寄存器和一次写入四个命令字。
int reply(uint8_t *p, int length, const RegisterMap &registers) {
  auto exception = [&](uint8_t code) {
    put(p+4, 3);
    p[7] |= 0x80;
    p[8] = code;
    return 9;
  };
  if (p[6] != 1) return exception(11);
  if (p[7] != 3 && p[7] != 16) return exception(1);
  if (length < 12) return exception(3);
  const int start = word(p+8), count = word(p+10);
  if (p[7] == 3) {
    const auto values = registers.read();
    if (length != 12 || !count || count > 125) return exception(3);
    if (start + count > int(values.size())) return exception(2);
    put(p+4, 3+2*count);
    p[8] = uint8_t(2*count);
    for (int i=0; i<count; ++i) put(p+9+2*i, values[start+i]);
    return 9+2*count;
  }
  if ((start != 0 && start != 12) || (count != 4 && count != 8)) return exception(2);
  if (length != 13+2*count || p[12] != 2*count) return exception(3);
  if ((count==8) != (start==0 && word(p+13)==6)) return exception(3);
  uint64_t sample=0;
  for (int i=4;i<count;++i) sample=(sample<<16)|word(p+13+2*i);
  const uint32_t id = uint32_t(word(p+15)) << 16 | word(p+17);
  const auto error = registers.write({uint16_t(start),word(p+13),id,word(p+19),sample});
  if (error) return exception(error);
  put(p+4, 6);
  return 12;
}

struct Connection {
  SOCKET fd = INVALID_SOCKET;
  uint8_t data[260]{};
  int received = 0, needed = 6, sent = 0, pending = 0;
  using Clock = std::chrono::steady_clock;
  Clock::time_point lastIo = Clock::now();
  void close() {
    if (fd != INVALID_SOCKET) closesocket(fd);
    fd = INVALID_SOCKET;
    received = sent = pending = 0;
    needed = 6;
  }
  bool transferred(int n) {
    if (n > 0) { lastIo = Clock::now(); return true; }
    if (!n || WSAGetLastError() != WSAEWOULDBLOCK) close();
    return false;
  }
  // 逐段收齐报头和正文，下一帧留在 TCP 缓冲。每次扫描至多执行一条指令。
  bool poll(const RegisterMap &registers) {
    if (Clock::now()-lastIo > std::chrono::seconds(30)) { close(); return false; }
    while (!pending) {
      int n = recv(fd, reinterpret_cast<char *>(data)+received, needed-received, 0);
      if (!transferred(n)) return false;
      received += n;
      if (received < needed) return false;
      if (needed == 6) {
        const int len = word(data+4);
        if (word(data+2) || len < 2 || len > 254) { close(); return false; }
        needed += len;
      } else {
        pending = reply(data, received, registers);
        received = 0;
        needed = 6;
      }
    }
    int n = send(fd, reinterpret_cast<char *>(data)+sent, pending-sent, 0);
    if (transferred(n)) {
      sent += n;
      if (sent == pending) sent = pending = 0;
    }
    return true;
  }
};
}

struct ModbusServer::Impl {
  SOCKET listener = INVALID_SOCKET;
  std::array<Connection,4> clients;
  Impl() {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2,2), &data)) throw std::runtime_error("WSAStartup failed");
  }
  ~Impl() {
    for (auto &c : clients) c.close();
    if (listener != INVALID_SOCKET) closesocket(listener);
    WSACleanup();
  }
};

ModbusServer::ModbusServer(uint16_t port) : impl(new Impl) {
  auto &fd = impl->listener;
  fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(port);
  u_long nonblocking = 1;
  if (fd == INVALID_SOCKET || ioctlsocket(fd, FIONBIO, &nonblocking) ||
      bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) || listen(fd, 4))
    throw std::runtime_error("Modbus cannot listen on 127.0.0.1:" + std::to_string(port));
}
ModbusServer::~ModbusServer() = default;

void ModbusServer::scan(const RegisterMap &registers) {
  for (auto &c : impl->clients) {
    if (c.fd == INVALID_SOCKET) {
      c.fd = accept(impl->listener, nullptr, nullptr);
      if (c.fd == INVALID_SOCKET) continue;
      c.lastIo = Connection::Clock::now();
    }
    c.poll(registers);
  }
}
