// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/usb_internet.h"
#include "opensampl/usb_dhcp.h"

#include <arpa/inet.h>
#include <arpa/nameser.h>
#include <array>
#include <chrono>
#include <cstring>
#include <ifaddrs.h>
#include <poll.h>
#include <random>
#include <resolv.h>
#include <sys/socket.h>
#include <unistd.h>

#if defined(__linux__)
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#endif

namespace opensampl_plugins {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Socket {
    int fd = -1;
    ~Socket() { if (fd >= 0) close(fd); }
};

bool readable(int fd, Clock::time_point deadline, const std::atomic<bool>& cancel) {
    while (!cancel.load() && Clock::now() < deadline) {
        pollfd socket {fd, POLLIN, 0};
        if (poll(&socket, 1, 100) > 0) return (socket.revents & POLLIN) != 0;
    }
    return false;
}

juce::String addressText(in_addr_t ip) {
    std::array<char, INET_ADDRSTRLEN> text {};
    return inet_ntop(AF_INET, &ip, text.data(), text.size()) ? juce::String(text.data()) : juce::String();
}

#if defined(__linux__)
constexpr auto stockAddress = "192.168.155.1";
using namespace opensampl_plugins::dhcp;

Lease requestLease(const juce::String& interface, const std::atomic<bool>& cancel) {
    Socket wire {socket(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(ETH_P_IP))};
    if (wire.fd < 0) return {};
    sockaddr_ll source {};
    source.sll_family = AF_PACKET;
    source.sll_protocol = htons(ETH_P_IP);
    ifaddrs* interfaces = nullptr;
    if (getifaddrs(&interfaces)) return {};
    for (auto* item = interfaces; item; item = item->ifa_next) {
        if (item->ifa_addr && item->ifa_addr->sa_family == AF_PACKET && interface == item->ifa_name) {
            const auto& link = *reinterpret_cast<const sockaddr_ll*>(item->ifa_addr);
            if (link.sll_halen == 6) source = link;
            break;
        }
    }
    freeifaddrs(interfaces);
    source.sll_protocol = htons(ETH_P_IP);
    if (!source.sll_ifindex || bind(wire.fd, reinterpret_cast<sockaddr*>(&source), sizeof(source))) return {};
    auto broadcast = source;
    std::fill_n(broadcast.sll_addr, 6, 255);
    const uint32_t xid = std::random_device{}();
    const auto request = [&](const Lease& offer) {
        const auto packet = dhcpRequest(xid, source.sll_addr, offer);
        const unsigned expected = offer.ip ? 5 : 2;
        for (int attempt = 0; attempt < 3 && !cancel.load(); ++attempt) {
            if (sendto(wire.fd, packet.data(), packet.size(), 0, reinterpret_cast<sockaddr*>(&broadcast),
                       sizeof(broadcast)) != ssize_t(packet.size())) break;
            const auto deadline = Clock::now() + 1200ms;
            while (readable(wire.fd, deadline, cancel)) {
                std::array<uint8_t, 1536> reply {};
                const auto received = recv(wire.fd, reply.data(), reply.size(), 0);
                if (received < ssize_t(ipAndUdp) || (reply[0] >> 4) != 4 || reply[9] != 17) continue;
                const size_t ip = (reply[0] & 15) * 4;
                if (ip < 20 || size_t(received) < ip + 8 || reply[ip] || reply[ip + 1] != 67 ||
                    reply[ip + 2] || reply[ip + 3] != 68) continue;
                const auto udp = size_t(reply[ip + 4]) * 256 + reply[ip + 5];
                if (udp < 8 || ip + udp > size_t(received)) continue;
                const auto lease = parseDhcp(reply.data() + ip + 8, udp - 8, xid, source.sll_addr);
                if (lease.type == expected && lease.ip && lease.server && (!offer.ip || (lease.ip == offer.ip && lease.server == offer.server)))
                    return lease;
            }
        }
        return Lease{};
    };
    const auto offer = request({});
    if (!offer.ip) return {};
    auto lease = request(offer);
    if (lease.ip) {
        if (!lease.mask) lease.mask = offer.mask;
        if (!lease.router) lease.router = offer.router;
        if (!lease.dns[0]) lease.dns = offer.dns;
    }
    return lease;
}

juce::String usbInterface() {
    ifaddrs* entries = nullptr;
    if (getifaddrs(&entries)) return {};
    juce::String found;
    for (auto* item = entries; item; item = item->ifa_next)
        if (item->ifa_addr && item->ifa_addr->sa_family == AF_INET &&
            reinterpret_cast<const sockaddr_in*>(item->ifa_addr)->sin_addr.s_addr == inet_addr(stockAddress)) {
            found = item->ifa_name;
            break;
        }
    freeifaddrs(entries);
    return found;
}
#endif
} // namespace

struct UsbInternet::Impl {
    juce::String problem, interface, local, cidr, subnet, gateway, table, ip;
    in_addr_t source = 0;
    std::array<in_addr_t, 3> dns {};
    bool addressAdded = false, subnetAdded = false, defaultAdded = false, ruleAdded = false;

    bool command(juce::StringArray arguments) const {
        juce::ChildProcess child;
        arguments.insert(0, "-4");
        arguments.insert(0, ip);
        if (!child.start(arguments)) return false;
        if (!child.waitForProcessToFinish(2500)) { child.kill(); return false; }
        return child.getExitCode() == 0;
    }

    ~Impl() {
        if (ruleAdded) command({"rule", "del", "from", local + "/32", "table", table});
        if (defaultAdded) command({"route", "del", "default", "via", gateway, "dev", interface, "table", table});
        if (subnetAdded) command({"route", "del", subnet, "dev", interface, "table", table});
        if (addressAdded) command({"address", "del", cidr, "dev", interface});
    }
};

UsbInternet::UsbInternet(const std::atomic<bool>& cancel) : state(std::make_unique<Impl>()) {
#if defined(__linux__)
    auto& route = *state;
    route.interface = usbInterface();
    if (route.interface.isEmpty()) {
        route.problem = "Connect the MPC USB network.";
        return;
    }
    const auto lease = requestLease(route.interface, cancel);
    const auto prefix = prefixLength(lease.mask);
    if (!lease.ip || !lease.router || !prefix || prefix >= 31 || (lease.ip & lease.mask) != (lease.router & lease.mask)) {
        route.problem = "Enable Internet Sharing to the MPC on your computer.";
        return;
    }
    route.source = lease.ip;
    route.dns = lease.dns;
    if (!route.dns[0]) route.dns[0] = lease.router;
    route.local = addressText(lease.ip);
    route.cidr = route.local + "/" + juce::String(prefix);
    route.subnet = addressText(lease.ip & lease.mask) + "/" + juce::String(prefix);
    route.gateway = addressText(lease.router);
    route.table = juce::String(20000 + getpid() % 10000);
    for (const auto* path : {"/usr/sbin/ip", "/sbin/ip", "/usr/bin/ip", "/bin/ip"})
        if (access(path, X_OK) == 0) { route.ip = path; break; }

    // No global default route or DNS settings are changed. Curl and DNS use
    // the leased address so only those sockets match this source rule.
    route.problem = "Could not set up the shared USB connection.";
    if (route.ip.isEmpty() || cancel.load() || route.local == stockAddress ||
        !(route.addressAdded = route.command({"address", "add", route.cidr, "dev", route.interface, "noprefixroute", "valid_lft", "180", "preferred_lft", "180"}))) return;
    if (!(route.subnetAdded = route.command({"route", "add", route.subnet, "dev", route.interface,
                                            "src", route.local, "table", route.table}))) return;
    if (!(route.defaultAdded = route.command({"route", "add", "default", "via", route.gateway,
                                             "dev", route.interface, "onlink", "table", route.table}))) return;
    if (!(route.ruleAdded = route.command({"rule", "add", "from", route.local + "/32", "table", route.table}))) return;
    route.problem.clear();
#else
    (void) cancel;
    state->problem = "USB Internet Sharing requires the MPC.";
#endif
}

UsbInternet::~UsbInternet() = default;
juce::String UsbInternet::error() const { return state->problem; }
juce::String UsbInternet::address() const { return state->local; }

juce::String UsbInternet::resolveIPv4(const juce::String& host, const std::atomic<bool>& cancel) const {
    std::array<unsigned char, 512> query {};
    const auto size = res_mkquery(ns_o_query, host.toRawUTF8(), ns_c_in, ns_t_a, nullptr, 0, nullptr,
                                  query.data(), int(query.size()));
    if (size <= 0) return {};
    for (const auto server : state->dns) {
        if (!server || cancel.load()) continue;
#if defined(__linux__)
        Socket stream {socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0)};
#else
        Socket stream {socket(AF_INET, SOCK_DGRAM, 0)};
#endif
        sockaddr_in local {}, remote {};
        local.sin_family = remote.sin_family = AF_INET;
        local.sin_addr.s_addr = state->source;
        remote.sin_addr.s_addr = server;
        remote.sin_port = htons(53);
        if (stream.fd < 0 || bind(stream.fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) ||
            connect(stream.fd, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) ||
            send(stream.fd, query.data(), size_t(size), 0) != size) continue;
        if (!readable(stream.fd, Clock::now() + 2s, cancel)) continue;
        std::array<unsigned char, 4096> reply {};
        const auto received = recv(stream.fd, reply.data(), reply.size(), 0);
        ns_msg message;
        if (received < 12 || query[0] != reply[0] || query[1] != reply[1] ||
            ns_initparse(reply.data(), int(received), &message) != 0) continue;
        juce::StringArray addresses;
        for (int i = 0; i < ns_msg_count(message, ns_s_an); ++i) {
            ns_rr record;
            if (ns_parserr(&message, ns_s_an, i, &record) == 0 &&
                ns_rr_type(record) == ns_t_a && ns_rr_class(record) == ns_c_in && ns_rr_rdlen(record) == 4) {
                in_addr_t answer;
                std::memcpy(&answer, ns_rr_rdata(record), sizeof(answer));
                addresses.addIfNotAlreadyThere(addressText(answer));
            }
        }
        if (!addresses.isEmpty()) return addresses.joinIntoString(",");
    }
    return {};
}

} // namespace opensampl_plugins
