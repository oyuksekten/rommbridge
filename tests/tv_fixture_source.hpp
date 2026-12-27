// Compiled only by tv_service.sh. Never use a client-provided URL or credential.
#pragma once
#include "rb/tv_source.hpp"
#include <chrono>
#include <cstdlib>
#include <thread>

inline rb::FetchEnd fixture_source(const rb::tv::SavedPackage& item, rb::StreamSource& source,
                                   const std::atomic<bool>& stop) {
    using namespace rb;
    const auto& p = item.package;
    if (item.ps5 || p.game != 400 || (p.file != 800 && p.file != 801)) return FetchEnd::Missing;
    const uint64_t bytes = p.file == 800 ? 3145759 : 4097;
    if (p.bytes != bytes) return FetchEnd::Changed;
    const auto port = std::getenv("RB_PORT_TV");
    const auto cert = std::getenv("RB_CERTIFICATES");
    if (!port || !cert) return FetchEnd::Offline;
    const auto origin = "https://localhost:" + std::string(port);
    auto result = tv::open_source(source, {p.file, bytes, p.file == 800 ? "base.pkg" : "extra.pkg"},
                                  origin, "rmm_test", [ca = std::string(cert) + "/tv.pem"] {
                                      return curl_http(ca);
                                  }, stop);
    if (result == FetchEnd::Complete) {
        // Leave a deterministic polling window to pause between ranges.
        auto fetch = std::move(source.fetch);
        source.fetch = [fetch](uint64_t from, uint64_t end, const Sink& sink, const std::atomic<bool>& stop) {
            auto rc = fetch(from, end, sink, stop);
            if (from == 0) std::this_thread::sleep_for(std::chrono::milliseconds(300));
            return rc;
        };
    }
    return result;
}
