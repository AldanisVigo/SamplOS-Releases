// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/plugin_http.h"

#include <curl/curl.h>
#include <chrono>
#include <string_view>

#if defined(SAMPLOS_BUNDLED_CA)
#include <samplos-curl-ca.h>
#endif

namespace opensampl_plugins {
namespace {
struct Transfer {
    const HttpSink& sink;
    const std::atomic<bool>& cancel;
    size_t budget;
    bool tooLarge = false, writeFailed = false;
    int status = 0;
};

size_t header(char* data, size_t size, size_t count, void* context) {
    const auto length = size * count;
    auto& transfer = *static_cast<Transfer*>(context);
    const std::string_view text(data, length);
    if (text.substr(0, 5) == "HTTP/") {
        const auto status = text.find(' ');
        if (status != std::string_view::npos && text.size() >= status + 4) {
            const auto digits = text.substr(status + 1, 3);
            if (digits.find_first_not_of("0123456789") == std::string_view::npos)
                transfer.status = (digits[0] - '0') * 100 + (digits[1] - '0') * 10 + digits[2] - '0';
        }
    }
    return length;
}

size_t body(char* data, size_t size, size_t count, void* context) {
    auto& transfer = *static_cast<Transfer*>(context);
    const auto length = size * count;
    if (transfer.cancel.load()) return 0;
    if (length > transfer.budget) { transfer.tooLarge = true; return 0; }
    transfer.budget -= length;
    if (transfer.status == 200 && !transfer.sink(data, length)) {
        transfer.writeFailed = true;
        return 0;
    }
    return length;
}

int progress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<Transfer*>(context)->cancel.load() ? 1 : 0;
}
} // namespace

const juce::StringArray& releaseHosts() {
    static const juce::StringArray hosts {"github.com", "raw.githubusercontent.com", "release-assets.githubusercontent.com",
                                         "github-releases.githubusercontent.com", "objects.githubusercontent.com"};
    return hosts;
}

juce::String httpsHost(const juce::String& url) {
    if (!url.startsWith("https://") || url.length() > 4096) return {};
    for (auto point : url) if (point <= 32 || point == 127 || point == '\\') return {};
    const auto host = url.substring(8).upToFirstOccurrenceOf("/", false, false).toLowerCase();
    return host.containsOnly("abcdefghijklmnopqrstuvwxyz0123456789.-") ? host : juce::String();
}

juce::String downloadHttps(const juce::String& url, const juce::StringArray& allowedHosts,
                            const UsbInternet* usb, size_t limit, const HttpSink& sink,
                            const std::atomic<bool>& cancel) {
    static const bool initialised = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    if (!initialised) return "Could not initialise HTTPS.";
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(120);
    auto current = url;
    for (int hop = 0; hop < 6; ++hop) {
        if (cancel.load()) return "Cancelled.";
        const auto host = httpsHost(current);
        if (host.isEmpty() || !allowedHosts.contains(host)) return "Unsupported Sample Mods download host.";
        const auto address = usb ? usb->resolveIPv4(host, cancel) : juce::String();
        if (usb && address.isEmpty()) return "Shared USB internet could not resolve " + host + ".";
        const auto remaining = duration_cast<milliseconds>(deadline - steady_clock::now()).count();
        if (remaining <= 0) return "The download timed out.";
        Transfer response {sink, cancel, limit};
        struct Request {
            CURL* handle = curl_easy_init();
            curl_slist* dns = nullptr;
            ~Request() {
                if (handle) curl_easy_cleanup(handle);
                if (dns) curl_slist_free_all(dns);
            }
        } request;
        if (!request.handle) return "Could not start an HTTPS download.";

        const auto setting = [&](CURLoption option, auto value) {
            return curl_easy_setopt(request.handle, option, value) == CURLE_OK;
        };
        if (!setting(CURLOPT_URL, current.toRawUTF8()) || !setting(CURLOPT_PROTOCOLS_STR, "https") ||
            !setting(CURLOPT_PROXY, "") ||
            !setting(CURLOPT_NOSIGNAL, 1L) || !setting(CURLOPT_FOLLOWLOCATION, 0L) ||
            !setting(CURLOPT_SSL_VERIFYHOST, 2L) || !setting(CURLOPT_SSL_VERIFYPEER, 1L) ||
            !setting(CURLOPT_USERAGENT, "SamplOS-Plugin-Manager") ||
            !setting(CURLOPT_CONNECTTIMEOUT, 8L) || !setting(CURLOPT_TIMEOUT_MS, long(remaining)) ||
            !setting(CURLOPT_LOW_SPEED_LIMIT, 256L) || !setting(CURLOPT_LOW_SPEED_TIME, 12L) ||
            !setting(CURLOPT_HEADERFUNCTION, header) || !setting(CURLOPT_HEADERDATA, &response) ||
            !setting(CURLOPT_WRITEFUNCTION, body) || !setting(CURLOPT_WRITEDATA, &response) ||
            !setting(CURLOPT_XFERINFOFUNCTION, progress) || !setting(CURLOPT_XFERINFODATA, &response) ||
            !setting(CURLOPT_NOPROGRESS, 0L)) return "Could not configure HTTPS.";
        if (usb) {
            const auto rule = host + ":443:" + address;
            request.dns = curl_slist_append(nullptr, rule.toRawUTF8());
            const auto local = usb->address();
            if (!request.dns || !setting(CURLOPT_INTERFACE, local.toRawUTF8()) ||
                !setting(CURLOPT_IPRESOLVE, long(CURL_IPRESOLVE_V4)) ||
                !setting(CURLOPT_RESOLVE, request.dns)) return "Could not select the shared USB connection.";
        }

#if defined(SAMPLOS_BUNDLED_CA)
        curl_blob authorities {const_cast<char*>(samplosCaBundle), sizeof(samplosCaBundle) - 1, CURL_BLOB_NOCOPY};
        if (!setting(CURLOPT_CAINFO_BLOB, &authorities)) return "Could not load HTTPS certificates.";
#endif
        const auto result = curl_easy_perform(request.handle);
        if (cancel.load()) return "Cancelled.";
        if (response.tooLarge) return "The download exceeds the supported size.";
        if (response.writeFailed) return "Can't write the download to the SD card.";
        if (result == CURLE_PEER_FAILED_VERIFICATION || result == CURLE_SSL_CACERT_BADFILE)
            return "HTTPS verification failed. Check the MPC date and certificates.";
        if (result != CURLE_OK) return "Download interrupted. Check Internet Sharing and try again.";
        if (response.status == 200) return {};
        char* redirect = nullptr;
        if ((response.status == 301 || response.status == 302 || response.status == 303 ||
             response.status == 307 || response.status == 308) &&
            curl_easy_getinfo(request.handle, CURLINFO_REDIRECT_URL, &redirect) == CURLE_OK && redirect) {
            current = juce::String::fromUTF8(redirect);
            continue;
        }
        return "Download unavailable (HTTP " + juce::String(response.status) + ").";
    }
    return "The release redirected too many times.";
}

} // namespace opensampl_plugins
