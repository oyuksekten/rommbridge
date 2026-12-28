// An Http that also tells whether the server answered, for the dot beside its name in the menu.
#pragma once
#include "rb/http.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace rb {

class NotingHttp final : public Http {
public:
    // note: called on the Http's thread with the request's address. It must not throw.
    NotingHttp(std::unique_ptr<Http> http, std::function<void(const std::string& url, bool answered)> note)
        : http_(std::move(http)), note_(std::move(note)) {}

    Net send(const Request& request, Reply& reply) override {
        const Net net = http_->send(request, reply);
        // A proxy can answer for a RomM that is down.
        if (net == Net::Ok) note_(request.url, reply.status < 500);
        else if (net == Net::TooLarge) note_(request.url, true);
        else if (net == Net::Offline || net == Net::BadCertificate) note_(request.url, false);
        return net;  // the others say nothing about the server
    }
    FetchEnd fetch(const Fetch& request, const Sink& sink) override {
        bool told = false;
        const FetchEnd end = http_->fetch(request, [&](const char* data, size_t size) {
            if (!std::exchange(told, true)) note_(request.url, true);  // not only at the end, which can be hours later
            return sink(data, size);
        });
        switch (end) {
            case FetchEnd::Offline:
            case FetchEnd::BadCertificate:
            case FetchEnd::ServerBusy: note_(request.url, false); break;
            case FetchEnd::Complete:
            case FetchEnd::Unauthorized:
            case FetchEnd::Missing:
            case FetchEnd::Changed: note_(request.url, true); break;
            case FetchEnd::Stopped:
            case FetchEnd::SinkFailed:
            case FetchEnd::Redirected: break;
        }
        return end;
    }

private:
    const std::unique_ptr<Http> http_;
    const std::function<void(const std::string&, bool)> note_;
};

}  // namespace rb
