// See wm_link.h.
#include "wm_link.h"

#include <cstdio>
#include <deque>
#include <utility>

#ifndef _WIN32
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace ntr {

namespace {

std::unique_ptr<WmLink> g_link;
uint64_t g_tick = 0;

class DelayedLink final : public WmLink {
public:
    DelayedLink(std::unique_ptr<WmLink> link, uint32_t frames) : link_(std::move(link)), frames_(frames) {}
    void send(const std::vector<uint8_t>& message) override { link_->send(message); }
    bool receive(std::vector<uint8_t>& message) override {
        std::vector<uint8_t> m;
        while (link_->receive(m)) held_.push_back({g_tick + frames_, std::move(m)});
        if (held_.empty() || held_.front().first > g_tick) return false;
        message = std::move(held_.front().second);
        held_.pop_front();
        return true;
    }
    uint8_t side() const override { return link_->side(); }

private:
    std::unique_ptr<WmLink> link_;
    uint32_t frames_;
    std::deque<std::pair<uint64_t, std::vector<uint8_t>>> held_;
};

#ifndef _WIN32
class LocalLink final : public WmLink {
public:
    LocalLink(int fd, uint16_t mine, uint16_t theirs) : fd_(fd), mine_(mine), theirs_(theirs) {}
    ~LocalLink() override { ::close(fd_); }
    void send(const std::vector<uint8_t>& message) override {
        const sockaddr_in to = address(theirs_);
        (void)::sendto(fd_, message.data(), message.size(), 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
    }
    bool receive(std::vector<uint8_t>& message) override {
        uint8_t buffer[2048];
        sockaddr_in from{};
        socklen_t len = sizeof from;
        for (;;) {
            const ssize_t n = ::recvfrom(fd_, buffer, sizeof buffer, 0, reinterpret_cast<sockaddr*>(&from), &len);
            if (n < 0) return false;
            if (ntohs(from.sin_port) != theirs_) continue;
            message.assign(buffer, buffer + n);
            return true;
        }
    }
    uint8_t side() const override { return mine_ < theirs_ ? 0 : 1; }

    static sockaddr_in address(uint16_t port) {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        return a;
    }

private:
    int fd_;
    uint16_t mine_, theirs_;
};
#endif

}  // namespace

static WmTap g_tap = nullptr;
void wm_tap_set(WmTap tap) { g_tap = tap; }
WmTap wm_tap() { return g_tap; }

WmLink* wm_link() { return g_link.get(); }
void wm_link_set(std::unique_ptr<WmLink> link) { g_link = std::move(link); }
void wm_link_tick() { g_tick++; }

std::unique_ptr<WmLink> wm_link_local(const std::string& spec) {
#ifdef _WIN32
    (void)spec;
    return nullptr;
#else
    unsigned mine = 0, theirs = 0;
    if (std::sscanf(spec.c_str(), "%u:%u", &mine, &theirs) != 2) return nullptr;
    if (mine == 0 || theirs == 0 || mine > 0xFFFF || theirs > 0xFFFF || mine == theirs) return nullptr;
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return nullptr;
    const sockaddr_in at = LocalLink::address(uint16_t(mine));
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&at), sizeof at) != 0 ||
        ::fcntl(fd, F_SETFL, O_NONBLOCK) != 0) {
        ::close(fd);
        return nullptr;
    }
    return std::make_unique<LocalLink>(fd, uint16_t(mine), uint16_t(theirs));
#endif
}

std::unique_ptr<WmLink> wm_link_delayed(std::unique_ptr<WmLink> link, uint32_t frames) {
    if (!link || frames == 0) return link;
    return std::make_unique<DelayedLink>(std::move(link), frames);
}

}  // namespace ntr
