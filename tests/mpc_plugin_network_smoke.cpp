// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/plugin_catalog.h"
#include "opensampl/plugin_http.h"
#include "opensampl/usb_dhcp.h"
#include <cstdio>
#include <cstdlib>

namespace {
void require(bool condition, const juce::String& message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message.toRawUTF8());
    std::exit(1);
}

void checkLease() {
    using namespace opensampl_plugins::dhcp;
    const uint8_t mac[] {2, 0, 0, 0, 0, 9};
    constexpr uint32_t xid = 0x12345678;
    auto packet = dhcpRequest(xid, mac, {});
    require(packet[0] == 0x45 && packet[21] == 68 && packet[23] == 67, "Invalid DHCP frame envelope.");
    auto* payload = packet.data() + ipAndUdp;
    require(payload[10] == 128 && payload[242] == 1, "Discover did not request a broadcast reply.");
    payload[0] = 2;
    const std::array<uint8_t, 4> ip {192, 168, 137, 20};
    std::copy(ip.begin(), ip.end(), payload + 16);
    const std::array<uint8_t, 22> options {53,1,2, 1,4,255,255,255,0, 3,4,192,168,137,1,
                                            54,4,192,168,137,1, 255};
    std::copy(options.begin(), options.end(), payload + dhcpHeader);
    const auto lease = parseDhcp(payload, dhcpHeader + options.size(), xid, mac);
    require(lease.type == 2 && lease.ip == inet_addr("192.168.137.20") && prefixLength(lease.mask) == 24 &&
        lease.router == inet_addr("192.168.137.1"), "A valid DHCP offer did not produce a lease.");
    require(parseDhcp(payload, dhcpHeader + 2, xid, mac).ip == 0 &&
        parseDhcp(payload, dhcpHeader + options.size(), xid + 1, mac).ip == 0,
        "A truncated or unrelated DHCP offer was accepted.");
    packet = dhcpRequest(xid, mac, lease);
    require(packet[ipAndUdp + 242] == 3 && packet[ipAndUdp + 243] == 50,
        "The DHCP request did not identify the offered address.");
}

juce::String checkCatalog(const juce::var& feed) {
    using namespace opensampl_plugins;
    const auto entries = catalogEntries(feed);
    require(entries.size() > 200, "Expected effects and instruments in Sample Mods.");
    Entry entry;
    for (const auto& row : entries)
        if (row.getProperty("id", {}).toString() == "knob-fx/echo-16-mpc") {
            entry.release = row;
            entry.canInstall = bool(row.getProperty("canInstall", false));
        }
    const auto options = packageOptions(entry);
    require(options.size() == 1 && httpsHost(options[0].getProperty("url", {}).toString()) == "raw.githubusercontent.com",
            "The ECHO-16 listing did not resolve to its published ZIP.");
    return options[0].getProperty("url", {}).toString();
}
}

int main(int argc, char** argv) {
    using namespace opensampl_plugins;
    checkLease();
    require(httpsHost("https://samplemods.com@elsewhere.test/") == juce::String() &&
        httpsHost("http://samplemods.com/catalog.json") == juce::String(), "Accepted a non-HTTPS or ambiguous URL.");
    const std::atomic<bool> cancel {false};
    if (argc == 2 && juce::String(argv[1]) == "--online") {
        juce::MemoryBlock catalog;
        const auto error = downloadHttps("https://samplemods.com/catalog.json", {"samplemods.com"}, nullptr,
                                         4 * 1024 * 1024, [&](const char* data, size_t count) {
            catalog.append(data, count);
            return true;
        }, cancel);
        require(error.isEmpty(), error);
        const auto release = checkCatalog(juce::JSON::parse(catalog.toString()));
        juce::MemoryBlock archive;
        const auto zipError = downloadHttps(release, releaseHosts(), nullptr, 128 * 1024 * 1024,
                                           [&](const char* data, size_t count) {
            archive.append(data, count);
            return true;
        }, cancel);
        require(zipError.isEmpty() && archive.getSize() > 1000 &&
            std::memcmp(archive.getData(), "PK", 2) == 0, "Could not download the catalog's ECHO-16 ZIP. " + zipError);
    } else if (argc == 2) checkCatalog(juce::JSON::parse(juce::File(argv[1])));
    std::puts("DHCP request parsing and HTTPS catalog checks passed.");
}
