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
// Nothing when there is no account file, when it is incomplete or damaged, or when it could not be read this time.
std::optional<Account> load_account(Files&);
// Part of disconnecting: call it after Romm::disconnect, whatever that returned. False when the token may still be there.
bool delete_account(Files&);

// What the player typed last as the server's address, right or wrong, so that it only has to be corrected at the next start. One with
// an @ isn't kept, because a password can stand before it. False when it isn't kept: then nothing is, also not the one before.
bool save_typed_address(Files&, const std::string& address);
// Empty when there is none, or when it could not be read.
std::string load_typed_address(Files&);

// Identifies this installation to RomM, so pairing again updates its device there instead of adding another.
// It is kept apart from the account and survives delete_account. `random` comes from the system's random number
// source, not from a clock, and is used only when no identifier is stored yet. When the new one can't be written, it lasts
// only for this run.
// unread: set to true when there is a file that can't be read now. Then the id is only for this run. unwritten: when there is none, and the
// new one couldn't be written.
std::string install_id(Files&, const std::array<uint8_t, 16>& random, bool* unread = nullptr, bool* unwritten = nullptr);
bool valid_install_id(std::string_view id);
// Its file.
std::string install_id_path();

}  // namespace rb
