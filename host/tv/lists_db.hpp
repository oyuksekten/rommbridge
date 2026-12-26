#pragma once
#include "lists_wire.hpp"
#include <sqlite3.h>
#include <openssl/sha.h>

namespace rb::host {
class ListDatabase {
    sqlite3* db_ = nullptr;
    struct Query {
        sqlite3_stmt* stmt = nullptr;
        ~Query() { sqlite3_finalize(stmt); }
    };
    bool query(Query& q, const char* sql, const char* host) {
        // Keep the plaintext server address out of the list database.
        unsigned char key[SHA256_DIGEST_LENGTH];
        if (!SHA256(reinterpret_cast<const unsigned char*>(host), std::strlen(host), key)) return false;
        return sqlite3_prepare_v2(db_, sql, -1, &q.stmt, nullptr) == SQLITE_OK &&
               sqlite3_bind_blob(q.stmt, 1, key, sizeof key, SQLITE_TRANSIENT) == SQLITE_OK;
    }
public:
    ListDatabase() = default;
    ListDatabase(const ListDatabase&) = delete;
    ~ListDatabase() { sqlite3_close(db_); }
    bool open(int profile) {
        const auto path = "lists-v1-" + std::to_string(profile) + ".sqlite";
        if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                            SQLITE_OPEN_NOFOLLOW, nullptr) != SQLITE_OK) return false;
        sqlite3_limit(db_, SQLITE_LIMIT_LENGTH, 8192);
        return sqlite3_exec(db_, "PRAGMA trusted_schema=OFF; PRAGMA secure_delete=ON; PRAGMA synchronous=FULL;"
                            "CREATE TABLE IF NOT EXISTS lists(host BLOB PRIMARY KEY, version INTEGER, data TEXT)",
                            nullptr, nullptr, nullptr) == SQLITE_OK;
    }
    std::string request(const char* host, std::string_view cmd) {
        if (!*host) return "RB2 ERROR";
        if (cmd.starts_with("RB2 GET ") && cmd.substr(8) == host) {
            Query q;
            if (!query(q, "SELECT version,data FROM lists WHERE host=?1", host)) return "RB2 ERROR";
            const auto rc = sqlite3_step(q.stmt);
            if (rc == SQLITE_DONE) return "RB2 LISTS 0 0 0";
            if (rc != SQLITE_ROW) return "RB2 ERROR";
            const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(q.stmt, 1));
            tv::LocalLists lists;
            if (!data || !decode({data, size_t(sqlite3_column_bytes(q.stmt, 1))}, lists) ||
                sqlite3_column_int64(q.stmt, 0) != sqlite3_int64(lists.revision)) return "RB2 ERROR";
            return "RB2 LISTS " + encode(lists);
        }
        const auto prefix = std::string("RB2 SET ") + host + " ";
        tv::LocalLists lists;
        if (!cmd.starts_with(prefix) || !decode(cmd.substr(prefix.size()), lists) ||
            lists.revision >= INT64_MAX - 1) return "RB2 INVALID";
        Query q;
        const char* sql = lists.revision ?
            "UPDATE lists SET version=?2,data=?3 WHERE host=?1 AND version=?2-1" :
            "INSERT OR IGNORE INTO lists(host,version,data) VALUES(?1,?2,?3)";
        ++lists.revision;
        auto value = encode(lists);
        if (!query(q, sql, host) || sqlite3_bind_int64(q.stmt, 2, lists.revision) != SQLITE_OK ||
            sqlite3_bind_text(q.stmt, 3, value.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK ||
            sqlite3_step(q.stmt) != SQLITE_DONE || sqlite3_changes(db_) != 1) return "RB2 ERROR";
        return "RB2 OK";
    }
};
}
