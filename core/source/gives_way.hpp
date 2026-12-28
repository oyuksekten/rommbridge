// The Http of a thread that also has something more urgent to do: Play, which mustn't wait for a server that doesn't answer. Then the
// request that runs ends, the other work is done, and the same is asked again. Whoever asked notices nothing of it, and to them the server
// hasn't failed. Only questions end so: a POST or a DELETE could have been done already.
#pragma once
#include "rb/http.hpp"

#include <utility>

namespace rb {

class GivesWay final : public Http {
public:
    // wanted: there is other work. do_it does that and sets it to false. It returns whether the request is still to be made. It must not
    // use this Http.
    // lookups: optional, see Outside::lookupsEnd. A PSP's lookup of a name doesn't ask keepGoing.
    GivesWay(std::unique_ptr<Http> http, const std::atomic<bool>& wanted, std::function<bool()> do_it,
             std::function<void(const std::atomic<bool>*)> lookups = nullptr)
        : http_(std::move(http)), wanted_(wanted), do_it_(std::move(do_it)), lookups_(std::move(lookups)) {}

    Net send(const Request& request, Reply& reply) override {
        if (request.method != "GET") return http_->send(request, reply);
        Request own = request;
        own.keepGoing = until_wanted(request.keepGoing);
        const Lookups ended(*this);
        for (;;) {
            const Net end = http_->send(own, reply);
            // A lookup that was ended is as if there were no server.
            if ((end != Net::Stopped && end != Net::Offline) || !wanted_ || !do_it_()) return end;
            reply = {};
        }
    }
    // What the sink has got stays, and the rest is asked for.
    FetchEnd fetch(const Fetch& request, const Sink& sink) override {
        Fetch own = request;
        std::string version;
        if (!own.validator) own.validator = &version;
        own.keepGoing = until_wanted(request.keepGoing);
        uint64_t got = 0;
        const Sink counted = [&](const char* data, size_t size) {
            if (!sink(data, size)) return false;
            got += size;
            return true;
        };
        const Lookups ended(*this);
        for (;;) {
            const FetchEnd end = http_->fetch(own, counted);
            if ((end != FetchEnd::Stopped && end != FetchEnd::Offline) || !wanted_ || !do_it_()) return end;
            own.offset = request.offset + got;
        }
    }

private:
    // While it exists, this thread's lookups end when there is other work.
    struct Lookups {
        const GivesWay& http;
        explicit Lookups(const GivesWay& of) : http(of) {
            if (http.lookups_) http.lookups_(&http.wanted_);
        }
        ~Lookups() {
            if (http.lookups_) http.lookups_(nullptr);
        }
        Lookups(const Lookups&) = delete;
        Lookups& operator=(const Lookups&) = delete;
    };
    std::function<bool()> until_wanted(const std::function<bool()>& goesOn) const {
        return [this, &goesOn] { return !wanted_ && (!goesOn || goesOn()); };
    }

    const std::unique_ptr<Http> http_;
    const std::atomic<bool>& wanted_;
    const std::function<bool()> do_it_;
    const std::function<void(const std::atomic<bool>*)> lookups_;
};

}  // namespace rb
