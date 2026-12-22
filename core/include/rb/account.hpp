#pragma once
#include "rb/files.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace rb {

struct Account {
    std::string origin, token, deviceId, installId;
    int tokenId = 0;
    bool operator==(const Account&) const = default;
};

// False when the file could not be written, or when load_account could not read it back: a value is
// missing or holds a control character, or the whole is over 64 KB.
bool save_account(Files&, const Account&);
// Nothing when there is no account file, or it is incomplete or damaged.
std::optional<Account> load_account(Files&);
// Part of disconnecting: call it after Romm::disconnect, whatever that returned. False when the token may still be there.
bool delete_account(Files&);

// Identifies this installation to RomM, so pairing again updates its device there instead of adding another.
// It is kept apart from the account and survives delete_account. `random` comes from the system's random number
// source, not from a clock, and is used only when no identifier is stored yet.
std::string install_id(Files&, const std::array<uint8_t, 16>& random);

}  // namespace rb
