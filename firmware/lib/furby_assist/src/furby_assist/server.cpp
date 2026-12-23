#include "furby_assist/server.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

#include "furby_core/log.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace furby {
namespace {

constexpr const char* kTag = "satellite";
constexpr Millis kSilentMs = 15000;     // Home Assistant pings every other second
constexpr size_t kAudioBacklog = 8192;  // stop adding microphone audio beyond this
constexpr size_t kOutputLimit = 65536;  // the peer has stopped reading for good
constexpr int kBlockedWaitMs = 5;       // retry interval while the speaker buffer is full

bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }

bool makeNonBlocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

}  // namespace

SatelliteServer::~SatelliteServer() {
  for (Connection& connection : connections_) drop(connection);
  if (listener_ >= 0) ::close(listener_);
}

bool SatelliteServer::listen(uint16_t port) {
  for (Connection& connection : connections_) connection.server = this;
  listener_ = socket(AF_INET, SOCK_STREAM, 0);
  if (listener_ < 0) return false;
  const int on = 1;
  setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(port);
  socklen_t length = sizeof(address);
  if (bind(listener_, reinterpret_cast<sockaddr*>(&address), length) != 0 ||
      ::listen(listener_, static_cast<int>(kMaxConnections)) != 0 || !makeNonBlocking(listener_) ||
      getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
    FURBY_LOGE(kTag, "cannot listen on port %u", port);
    ::close(listener_);
    listener_ = -1;
    return false;
  }
  port_ = ntohs(address.sin_port);
  return true;
}

void SatelliteServer::poll(Millis now, int timeout_ms) {
  now_ = now;
  fd_set readable;
  fd_set writable;
  FD_ZERO(&readable);
  FD_ZERO(&writable);
  int highest = listener_;
  if (listener_ >= 0) FD_SET(listener_, &readable);
  for (const Connection& connection : connections_) {
    if (connection.fd < 0) continue;
    if (connection.input_size == 0) {
      FD_SET(connection.fd, &readable);
    } else {
      timeout_ms = std::min(timeout_ms, kBlockedWaitMs);
    }
    if (!connection.output.empty()) FD_SET(connection.fd, &writable);
    highest = std::max(highest, connection.fd);
  }
  timeval timeout{timeout_ms / 1000, (timeout_ms % 1000) * 1000L};
  if (select(highest + 1, &readable, &writable, nullptr, &timeout) < 0) {
    FD_ZERO(&readable);
    FD_ZERO(&writable);
  }

  for (Connection& connection : connections_) {
    if (connection.fd >= 0 && FD_ISSET(connection.fd, &readable)) receive(connection);
    if (connection.fd >= 0 && connection.input_size > 0) consume(connection);
  }
  if (listener_ >= 0 && FD_ISSET(listener_, &readable)) acceptOne();

  session_.tick(now, active_ != nullptr && active_->output.size() < kAudioBacklog);
  if (active_ != nullptr) {
    active_->output += session_.output();
    session_.output().clear();
  }
  for (Connection& connection : connections_) {
    if (connection.fd < 0) continue;
    if (!connection.output.empty()) transmit(connection);
    // While its data waits for the speaker, the peer cannot be heard.
    if (connection.input_size > 0) connection.last_heard = now;
    if (connection.fd >= 0 && elapsed(now, connection.last_heard) >= kSilentMs) drop(connection);
  }
}

void SatelliteServer::acceptOne() {
  const int fd = accept(listener_, nullptr, nullptr);
  if (fd < 0) return;
  // A free slot, or else the connection that has been quiet for longest; never the active one.
  Connection* slot = nullptr;
  for (Connection& connection : connections_) {
    if (&connection == active_) continue;
    if (connection.fd < 0) {
      slot = &connection;
      break;
    }
    if (slot == nullptr || elapsed(now_, connection.last_heard) > elapsed(now_, slot->last_heard)) {
      slot = &connection;
    }
  }
  if (slot != nullptr) drop(*slot);
  if (slot == nullptr || !makeNonBlocking(fd)) {
    ::close(fd);
    return;
  }
  const int on = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
  slot->fd = fd;
  slot->reader = EventReader();
  slot->last_heard = now_;
}

void SatelliteServer::receive(Connection& connection) {
  const ssize_t received = recv(connection.fd, connection.input.data(), connection.input.size(), 0);
  if (received > 0) {
    connection.input_size = static_cast<size_t>(received);
    connection.input_used = 0;
    connection.last_heard = now_;
  } else if (received == 0 || !wouldBlock()) {
    drop(connection);
  }
}

void SatelliteServer::consume(Connection& connection) {
  connection.input_used +=
      connection.reader.feed(connection.input.data() + connection.input_used,
                             connection.input_size - connection.input_used, connection);
  if (connection.reader.failed()) {
    FURBY_LOGW(kTag, "malformed data, closing the connection");
    drop(connection);
  } else if (connection.input_used >= connection.input_size) {
    connection.input_size = 0;
  }
}

void SatelliteServer::transmit(Connection& connection) {
  const ssize_t sent =
      send(connection.fd, connection.output.data(), connection.output.size(), MSG_NOSIGNAL);
  if (sent > 0) {
    connection.output.erase(0, static_cast<size_t>(sent));
  } else if (sent < 0 && !wouldBlock()) {
    drop(connection);
    return;
  }
  if (connection.output.size() > kOutputLimit) drop(connection);
}

void SatelliteServer::drop(Connection& connection) {
  if (connection.fd < 0) return;
  ::close(connection.fd);
  connection.fd = -1;
  connection.output.clear();
  connection.output.shrink_to_fit();
  connection.input_size = 0;
  if (active_ == &connection) {
    active_ = nullptr;
    session_.close(now_);
  }
}

void SatelliteServer::activate(Connection& connection) {
  if (active_ != nullptr && active_ != &connection) drop(*active_);
  active_ = &connection;
  session_.open(now_);
}

std::string SatelliteServer::info() const {
  JsonDocument data;
  for (const char* service : {"asr", "tts", "handle", "intent", "wake", "mic", "snd"}) {
    data[service].to<JsonArray>();
  }
  const JsonObject satellite = data["satellite"].to<JsonObject>();
  satellite["name"] = identity_.name;
  satellite["description"] = "Furby (1998) with an ESP32";
  satellite["installed"] = true;
  satellite["version"] = identity_.version;
  satellite["has_vad"] = false;
  const JsonObject attribution = satellite["attribution"].to<JsonObject>();
  attribution["name"] = "esp32-furby";
  attribution["url"] = "https://github.com/d03n3rfr1tz3/esp32-furby";
  std::string out;
  appendEvent(out, "info", data.as<JsonObjectConst>());
  return out;
}

void SatelliteServer::Connection::onEvent(const std::string& type, JsonVariantConst data,
                                          size_t payload_size) {
  if (type == "describe") {
    output += server->info();
  } else if (type == "ping") {
    appendEvent(output, "pong", data.as<JsonObjectConst>());
  } else if (type == "run-satellite") {
    server->activate(*this);
  } else if (server->active_ == this) {
    if (type == "pause-satellite") {
      server->active_ = nullptr;
      server->session_.close(server->now_);
    } else {
      server->session_.onEvent(type, data, payload_size);
    }
  }
}

size_t SatelliteServer::Connection::onPayload(const uint8_t* data, size_t size) {
  return server->active_ == this ? server->session_.onPayload(data, size) : size;
}

}  // namespace furby
