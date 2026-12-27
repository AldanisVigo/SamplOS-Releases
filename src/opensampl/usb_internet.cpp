// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/usb_internet.h"
#include "opensampl/usb_dhcp.h"

#include <arpa/inet.h>
#include <arpa/nameser.h>
#include <array>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ifaddrs.h>
#include <poll.h>
#include <random>
#include <resolv.h>
#include <sys/socket.h>
#include <unistd.h>

#if defined(__linux__)
#include <linux/fib_rules.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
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

template<class Payload>
class RoutingRequest {
public:
    RoutingRequest(unsigned type, bool add) {
        request.header.nlmsg_len = NLMSG_LENGTH(sizeof(Payload));
        request.header.nlmsg_type = uint16_t(type);
        request.header.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | (add ? NLM_F_CREATE | NLM_F_EXCL : 0);
        request.header.nlmsg_seq = 1;
    }

    Payload& payload() { return request.data; }

    template<class Value>
    void attribute(unsigned type, const Value& value) {
        const auto offset = NLMSG_ALIGN(request.header.nlmsg_len);
        const auto length = RTA_LENGTH(sizeof(value));
        if (offset + RTA_ALIGN(length) > sizeof(request)) { full = true; return; }
        auto* at = reinterpret_cast<char*>(&request) + offset;
        const rtattr header {uint16_t(length), uint16_t(type)};
        std::memcpy(at, &header, sizeof(header));
        std::memcpy(at + RTA_LENGTH(0), &value, sizeof(value));
        request.header.nlmsg_len = uint32_t(offset + length);
    }

    int send() const {
        Socket wire {socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE)};
        sockaddr_nl kernel {};
        kernel.nl_family = AF_NETLINK;
        if (full || wire.fd < 0 ||
            sendto(wire.fd, &request, request.header.nlmsg_len, 0,
                   reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) != ssize_t(request.header.nlmsg_len)) return -EIO;
        const std::atomic<bool> finishing {false};
        if (!readable(wire.fd, Clock::now() + 1s, finishing)) return -ETIMEDOUT;
        struct Ack { nlmsghdr header; nlmsgerr error; } ack {};
        sockaddr_nl sender {};
        socklen_t size = sizeof(sender);
        const auto received = recvfrom(wire.fd, &ack, sizeof(ack), 0, reinterpret_cast<sockaddr*>(&sender), &size);
        if (received < ssize_t(sizeof(ack)) || sender.nl_pid != 0 ||
            ack.header.nlmsg_type != NLMSG_ERROR || ack.header.nlmsg_seq != request.header.nlmsg_seq) return -EIO;
        if (ack.error.error && ack.error.error != -EOPNOTSUPP)
            std::fprintf(stderr, "SamplOS USB internet: routing request %u failed: %s\n",
                         request.header.nlmsg_type, std::strerror(-ack.error.error));
        return ack.error.error;
    }

private:
    struct { nlmsghdr header; Payload data; std::array<char, 128> attributes; } request {};
    bool full = false;
};

bool setAddress(unsigned interface, uint8_t prefix, in_addr_t source, bool add) {
    RoutingRequest<ifaddrmsg> request(add ? RTM_NEWADDR : RTM_DELADDR, add);
    request.payload().ifa_family = AF_INET;
    request.payload().ifa_prefixlen = prefix;
    request.payload().ifa_index = interface;
    request.attribute(IFA_LOCAL, source);
    request.attribute(IFA_ADDRESS, source);
    if (add) {
        request.attribute(IFA_FLAGS, uint32_t(IFA_F_NOPREFIXROUTE));
        request.attribute(IFA_CACHEINFO, ifa_cacheinfo {180, 180, 0, 0});
    }
    return request.send() == 0;
}

bool setRoute(unsigned interface, uint32_t table, uint8_t prefix, in_addr_t subnet,
              in_addr_t source, in_addr_t gateway, bool add, uint32_t metric = 0) {
    RoutingRequest<rtmsg> request(add ? RTM_NEWROUTE : RTM_DELROUTE, add);
    auto& route = request.payload();
    route.rtm_family = AF_INET;
    route.rtm_dst_len = prefix;
    route.rtm_protocol = RTPROT_STATIC;
    route.rtm_scope = gateway ? RT_SCOPE_UNIVERSE : RT_SCOPE_LINK;
    route.rtm_type = RTN_UNICAST;
    request.attribute(RTA_TABLE, table);
    request.attribute(RTA_OIF, uint32_t(interface));
    if (metric) request.attribute(RTA_PRIORITY, metric);
    if (prefix) request.attribute(RTA_DST, subnet);
    if (source && add) request.attribute(RTA_PREFSRC, source);
    if (gateway) {
        if (add) route.rtm_flags = RTNH_F_ONLINK;
        request.attribute(RTA_GATEWAY, gateway);
    }
    return request.send() == 0;
}

int setRule(uint32_t table, in_addr_t source, bool add) {
    RoutingRequest<fib_rule_hdr> request(add ? RTM_NEWRULE : RTM_DELRULE, add);
    request.payload().family = AF_INET;
    request.payload().src_len = 32;
    request.payload().action = FR_ACT_TO_TBL;
    request.attribute(FRA_TABLE, table);
    request.attribute(FRA_SRC, source);
    request.attribute(FRA_PRIORITY, table);
    return request.send();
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
    juce::String problem, local;
    in_addr_t source = 0;
    std::array<in_addr_t, 3> dns {};
#if defined(__linux__)
    unsigned interface = 0;
    uint8_t prefix = 0;
    uint32_t table = 0;
    in_addr_t subnet = 0, gateway = 0, mask = 0;
    bool addressAdded = false, subnetAdded = false, defaultAdded = false, ruleAdded = false;
    bool hostRoutesOnly = false;
    struct HostRoute { in_addr_t address, nextHop; };
    std::vector<HostRoute> hostRoutes;
    static constexpr uint32_t hostMetric = 42750;

    bool reach(in_addr_t address) {
        if (!hostRoutesOnly) return true;
        const auto first = ntohl(address) >> 24;
        if (!first || first == 127 || first >= 224) return false;
        if (std::any_of(hostRoutes.begin(), hostRoutes.end(), [address](const auto& route) {
            return route.address == address;
        })) return true;
        const auto nextHop = (address & mask) == subnet ? in_addr_t(0) : gateway;
        if (!setRoute(interface, RT_TABLE_MAIN, 32, address, source, nextHop, true, hostMetric)) return false;
        hostRoutes.push_back({address, nextHop});
        return true;
    }

    ~Impl() {
        for (auto route = hostRoutes.rbegin(); route != hostRoutes.rend(); ++route)
            setRoute(interface, RT_TABLE_MAIN, 32, route->address, 0, route->nextHop, false, hostMetric);
        if (ruleAdded) setRule(table, source, false);
        if (defaultAdded) setRoute(interface, table, 0, 0, 0, gateway, false);
        if (subnetAdded) setRoute(interface, table, prefix, subnet, 0, 0, false);
        if (addressAdded) setAddress(interface, prefix, source, false);
    }
#endif
};

UsbInternet::UsbInternet(const std::atomic<bool>& cancel) : state(std::make_unique<Impl>()) {
#if defined(__linux__)
    auto& route = *state;
    const auto interface = usbInterface();
    route.interface = if_nametoindex(interface.toRawUTF8());
    if (!route.interface) {
        route.problem = "Connect the MPC USB network.";
        return;
    }
    const auto lease = requestLease(interface, cancel);
    const auto prefix = prefixLength(lease.mask);
    if (!lease.ip || !lease.router || !prefix || prefix >= 31 || (lease.ip & lease.mask) != (lease.router & lease.mask)) {
        route.problem = "Enable Internet Sharing to the MPC on your computer.";
        return;
    }
    route.source = lease.ip;
    route.dns = lease.dns;
    if (!route.dns[0]) route.dns[0] = lease.router;
    route.local = addressText(lease.ip);
    route.prefix = uint8_t(prefix);
    route.subnet = lease.ip & lease.mask;
    route.mask = lease.mask;
    route.gateway = lease.router;
    route.table = uint32_t(20000 + getpid() % 10000);

    // Keep only the leased source in this policy table and leave the stock
    // address and default routes available to the rest of the device.
    route.problem = "Could not set up the shared USB connection.";
    if (cancel.load() || route.local == stockAddress ||
        !(route.addressAdded = setAddress(route.interface, route.prefix, route.source, true))) return;
    const int policy = setRule(route.table, route.source, true);
    if (policy == -EOPNOTSUPP) {
        // The MPC's stock kernel omits advanced IPv4 routing. It can still
        // reach the sharing router and each DNS/HTTPS peer via exact routes.
        route.hostRoutesOnly = true;
        if (!route.reach(route.gateway)) return;
    } else {
        if (policy != 0) return;
        route.ruleAdded = true;
        if (!(route.subnetAdded = setRoute(route.interface, route.table, route.prefix, route.subnet, route.source, 0, true))) return;
        if (!(route.defaultAdded = setRoute(route.interface, route.table, 0, 0, route.source, route.gateway, true))) return;
    }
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
        if (!state->reach(server)) continue;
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
#if defined(__linux__)
                if (!state->reach(answer)) continue;
#endif
                addresses.addIfNotAlreadyThere(addressText(answer));
            }
        }
        if (!addresses.isEmpty()) return addresses.joinIntoString(",");
    }
    return {};
}

} // namespace opensampl_plugins
