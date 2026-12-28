// An Http that counts the bytes of files, so that the log can say how fast a download was in the same minute as how long the frames took.
#pragma once
#include "rb/http.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

class CountingHttp final : public rb::Http {
public:
    // bytes: starts again after 4 GB, so read it each minute.
    CountingHttp(std::unique_ptr<rb::Http> http, std::atomic<uint32_t>& bytes) : http_(std::move(http)), bytes_(bytes) {}
    rb::Net send(const rb::Request& request, rb::Reply& reply) override { return http_->send(request, reply); }
    rb::FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override {
        return http_->fetch(request, [&](const char* data, size_t size) {
            bytes_ += static_cast<uint32_t>(size);
            return sink(data, size);
        });
    }

private:
    const std::unique_ptr<rb::Http> http_;
    std::atomic<uint32_t>& bytes_;
};
