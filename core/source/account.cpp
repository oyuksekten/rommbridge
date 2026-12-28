#include "rb/account.hpp"

#include "rb/console.hpp"
#include "rb/url.hpp"

#include <algorithm>
#include <charconv>

namespace rb {
namespace {

constexpr size_t maxBytes = 64 << 10;

// Built when used: the PSP's data folder is only known once the app runs.
std::string account_path() { return std::string(data_folder()) + "/account.txt"; }

std::string address_path() { return std::string(data_folder()) + "/address.txt"; }

FileResult read_text(Files& files, const std::string& path, std::string& text) {
    text.assign(maxBytes, '\0');
    size_t got = 0;
    const FileResult result = files.read(path, 0, text.data(), text.size(), got);
    text.resize(got);
    return result;
}

// Takes the line "<name> <value>" off the text.
bool take(std::string_view& text, std::string_view name, std::string& value) {
    const size_t end = text.find('\n');
    if (end == text.npos || !text.starts_with(name) || !text.substr(name.size()).starts_with(' ')) return false;
    value = text.substr(0, end).substr(name.size() + 1);
    text.remove_prefix(end + 1);
    return !value.empty() && std::ranges::none_of(value, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

// The last line shows that nothing was cut off.
std::string to_text(const Account& account) {
    return "RomMBridge account 1\norigin " + account.origin + "\ntoken " + account.token + "\ntokenId " +
           std::to_string(account.tokenId) + "\ndeviceId " + account.deviceId + "\ninstallId " + account.installId +
           "\nend\n";
}

std::optional<Account> from_text(std::string_view text) {
    Account account;
    std::string version, tokenId;
    if (!take(text, "RomMBridge account", version) || version != "1" || !take(text, "origin", account.origin) ||
        !take(text, "token", account.token) || !take(text, "tokenId", tokenId) ||
        !take(text, "deviceId", account.deviceId) || !take(text, "installId", account.installId) || text != "end\n")
        return {};
    const char* end = tokenId.data() + tokenId.size();
    const auto [stop, error] = std::from_chars(tokenId.data(), end, account.tokenId);
    if (error != std::errc() || stop != end || account.tokenId <= 0) return {};
    if (origin_of(account.origin) != account.origin) return {};
    return account;
}

std::string address_in(std::string_view text) {
    std::string version, address;
    const bool good = take(text, "RomMBridge address", version) && version == "1" && take(text, "address", address) && text == "end\n";
    return good && address.find('@') == address.npos ? address : "";
}

}  // namespace

bool valid_install_id(std::string_view id) { return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos; }

bool save_account(Files& files, const Account& account) {
    Account normal = account;
    normal.origin = origin_of(account.origin);
    const std::string text = to_text(normal);
    return text.size() <= maxBytes && from_text(text) == normal && files.write_atomic(account_path(), text);
}

std::optional<Account> load_account(Files& files) {
    std::string text;
    if (read_text(files, account_path(), text) != FileResult::Ok) return {};
    return from_text(text);
}

bool delete_account(Files& files) { return files.remove(account_path()); }

bool save_typed_address(Files& files, const std::string& address) {
    const std::string text = "RomMBridge address 1\naddress " + address + "\nend\n";
    const bool good = text.size() <= maxBytes && !address.empty() && address_in(text) == address;
    if (good && files.write_atomic(address_path(), text)) return true;
    files.remove(address_path());
    return false;
}

std::string load_typed_address(Files& files) {
    std::string text;
    if (read_text(files, address_path(), text) != FileResult::Ok) return {};
    return address_in(text);
}

std::string install_id_path() { return std::string(data_folder()) + "/install-id.txt"; }
std::string install_id(Files& files, const std::array<uint8_t, 16>& random, bool* unread, bool* unwritten) {
    std::string id;
    const FileResult stored = read_text(files, install_id_path(), id);
    if (stored == FileResult::Ok && valid_install_id(id)) return id;

    id.clear();
    for (const uint8_t byte : random) {
        id += "0123456789abcdef"[byte >> 4];
        id += "0123456789abcdef"[byte & 15];
    }
    if (stored != FileResult::Failed) {
        const bool written = files.write_atomic(install_id_path(), id);
        if (unwritten) *unwritten = !written;
    } else if (unread) {
        *unread = true;
    }
    return id;
}

}  // namespace rb
