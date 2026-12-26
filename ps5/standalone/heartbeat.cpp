// Native HTTP2 API as used by the pinned SDK's samples/http2_get.
#include "heartbeat.hpp"
#include "core/include/rb/romm_version.hpp"

#include <json-c/json.h>

#include <cstdint>
#include <cstdio>

extern "C" {
int sceNetInit();
int sceNetPoolCreate(const char*, int, int);
int sceNetPoolDestroy(int);
int sceSslInit(size_t);
int sceSslTerm(int);
int sceHttp2Init(int, int, size_t, int);
int sceHttp2Term(int);
int sceHttp2CreateTemplate(int, const char*, int, int);
int sceHttp2DeleteTemplate(int);
int sceHttp2CreateRequestWithURL(int, const char*, const char*, uint64_t);
int sceHttp2DeleteRequest(int);
int sceHttp2SetAutoRedirect(int, int);
int sceHttp2SetTimeOut(int, unsigned);
int sceHttp2AddRequestHeader(int, const char*, const char*, unsigned);
int sceHttp2SendRequest(int, const void*, size_t);
int sceHttp2GetStatusCode(int, int*);
int sceHttp2ReadData(int, void*, size_t);
}

namespace rb::preview {
namespace {
struct Handles {
    int pool = -1, ssl = -1, http = -1, agent = -1, request = -1;
    ~Handles() {
        if (request >= 0) sceHttp2DeleteRequest(request);
        if (agent >= 0) sceHttp2DeleteTemplate(agent);
        if (http >= 0) sceHttp2Term(http);
        if (ssl >= 0) sceSslTerm(ssl);
        if (pool >= 0) sceNetPoolDestroy(pool);
    }
};

CheckResult read_version(const char* data, int size) {
    CheckResult result{CheckState::BadReply};
    auto* parser = json_tokener_new_ex(16);
    if (!parser) return {CheckState::Unavailable};
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    auto* root = json_tokener_parse_ex(parser, data, size);
    const bool valid = json_tokener_get_error(parser) == json_tokener_success &&
                       json_tokener_get_parse_end(parser) == static_cast<size_t>(size);
    json_tokener_free(parser);
    json_object *system = nullptr, *version = nullptr;
    if (valid && json_object_is_type(root, json_type_object) && json_object_object_get_ex(root, "SYSTEM", &system) &&
        json_object_is_type(system, json_type_object) && json_object_object_get_ex(system, "VERSION", &version) &&
        json_object_is_type(version, json_type_string)) {
        const std::string_view text(json_object_get_string(version), json_object_get_string_len(version));
        if (text.size() < sizeof result.version &&
            text.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-+") == text.npos) {
            if (const auto supported = supported_romm(text)) {
                result.state = *supported ? CheckState::Ready : CheckState::TooOld;
                std::memcpy(result.version, text.data(), text.size());
            }
        }
    }
    json_object_put(root);
    return result;
}
}  // namespace

CheckResult send_https(const ServerAddress& server, const char* method, const char* path, const char* body,
                       const char* bearer, char* data, size_t capacity, size_t& used) {
    used = 0;
    if (!std::memchr(server.host, 0, sizeof server.host) || !ServerAddress::valid(server.host))
        return {CheckState::BadReply};
    char url[1024];
    const int length = std::snprintf(url, sizeof url, "https://%s%s", server.host, path);
    const auto thumbnail = [&] {
        std::string_view rest(path);
        constexpr std::string_view prefix = "/assets/romm/resources/roms/";
        if (std::string_view(method) != "GET" || !rest.starts_with(prefix)) return false;
        rest.remove_prefix(prefix.size());
        for (int i = 0; i < 2; ++i) {
            const auto n = rest.find_first_not_of("0123456789");
            if (!n || n > 10 || rest[n] != '/') return false;
            rest.remove_prefix(n + 1);
        }
        return rest == "cover/small.png";
    };
    if (length < 0 || static_cast<size_t>(length) >= sizeof url ||
        (!std::string_view(path).starts_with("/api/") && !thumbnail()))
        return {CheckState::BadReply};
    const size_t bytes = body ? std::strlen(body) : 0;

    // The network library lives for the application lifetime. Each request owns all other handles.
    static bool initialized = false;
    if (!initialized && sceNetInit() != 0) return {CheckState::Unavailable};
    initialized = true;
    Handles h;
    if ((h.pool = sceNetPoolCreate("RomMBridge", 64 * 1024, 0)) < 0 ||
        (h.ssl = sceSslInit(256 * 1024)) < 0 ||
        (h.http = sceHttp2Init(h.pool, h.ssl, 256 * 1024, 1)) < 0 ||
        (h.agent = sceHttp2CreateTemplate(h.http, "RomMBridge/0.1", 3, 1)) < 0 ||
        (h.request = sceHttp2CreateRequestWithURL(h.agent, method, url, bytes)) < 0 ||
        sceHttp2SetAutoRedirect(h.request, 0) != 0 || sceHttp2SetTimeOut(h.request, 10000000) != 0)
        return {CheckState::Unavailable};
    if (body && sceHttp2AddRequestHeader(h.request, "Content-Type", "application/json", 0) != 0)
        return {CheckState::Unavailable};
    char authorization[544]{};
    if (bearer) {
        if (std::strlen(bearer) > 512 || std::strpbrk(bearer, "\r\n")) return {CheckState::BadReply};
        std::snprintf(authorization, sizeof authorization, "Bearer %s", bearer);
        if (sceHttp2AddRequestHeader(h.request, "Authorization", authorization, 0) != 0)
            return {CheckState::Unavailable};
    }
    int status = 0;
    if (sceHttp2SendRequest(h.request, body, bytes) != 0 || sceHttp2GetStatusCode(h.request, &status) != 0)
        return {CheckState::Failed};
    if (status >= 300 && status < 400) return {CheckState::Redirect};
    if (status > 400) return {CheckState::HttpError, {}, status};
    while (used < capacity) {
        const int count = sceHttp2ReadData(h.request, data + used, capacity - used);
        if (count < 0 || static_cast<size_t>(count) > capacity - used) return {CheckState::Failed};
        if (!count) return {CheckState::Ready, {}, status};
        used += count;
    }
    return {CheckState::TooLarge};
}

CheckResult heartbeat(const ServerAddress& server) {
    char data[16384 + 1];
    size_t used = 0;
    const auto result = send_https(server, "GET", "/api/heartbeat", nullptr, nullptr, data, sizeof data, used);
    if (result.state != CheckState::Ready) return result;
    if (result.status != 200) return {CheckState::HttpError, {}, result.status};
    return read_version(data, static_cast<int>(used));
}
}  // namespace rb::preview
