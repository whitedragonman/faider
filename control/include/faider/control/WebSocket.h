#pragma once

// WebSocket (RFC 6455), text messages, on Winsock. The server listens on 127.0.0.1 only and refuses
// web pages from other sites: a browser always sends an Origin, and only none or a local one
// (localhost, 127.0.0.1, file:, null) is let in, so a page on the internet can't drive Faider.
// Each side runs its own IO thread; the control thread takes received messages and queues sends.
// Faider itself uses only the client (OBS); the server stands in for OBS in the checks.

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace faider::control {

class WebSocketServer {
public:
    ~WebSocketServer() { stop(); }

    // port 0: any free port (port() says which).
    bool start(uint16_t port, std::string& error);
    void stop();
    uint16_t port() const { return port_; }

    struct Message {
        uint64_t client = 0;
        std::string text;
    };
    std::vector<Message> take();  // received since the last call
    std::vector<uint64_t> takeJoined();  // clients whose handshake finished since the last call
    void send(uint64_t client, const std::string& text);
    void broadcast(const std::string& text);
    size_t clients() const { return clientCount_.load(); }
    uint32_t refused() const { return refused_.load(); }  // handshakes turned away (bad origin, not WebSocket)

private:
    void run();

    uint16_t port_ = 0;
    uintptr_t listener_ = ~uintptr_t(0);
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::vector<Message> inbox_;
    std::vector<uint64_t> joined_;
    std::deque<Message> outbox_;  // client 0: everyone
    std::atomic<size_t> clientCount_{0};
    std::atomic<uint32_t> refused_{0};
};

class WebSocketClient {
public:
    ~WebSocketClient() { close(); }
    // ws://host:port/path; `origin` (none if empty) for servers that want one.
    bool connect(const std::string& host, uint16_t port, const std::string& path, std::string& error, int timeoutMs = 3000,
                 const std::string& origin = {});
    bool send(const std::string& text);
    // The next text message, waiting up to timeoutMs.
    std::optional<std::string> receive(int timeoutMs);
    void close();
    bool connected() const { return socket_ != ~uintptr_t(0); }

private:
    bool readFrame(std::string& out, int timeoutMs);
    uintptr_t socket_ = ~uintptr_t(0);
    std::string buffer_;
};

// The handshake's accept value for a client's key (exposed for checks).
std::string acceptKeyFor(const std::string& clientKey);
bool originAllowed(const std::string& origin);

}  // namespace faider::control
