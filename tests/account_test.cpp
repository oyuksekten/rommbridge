#include "check.hpp"
#include "memory_files.hpp"
#include "rb/account.hpp"
#include "rb/console.hpp"

using rb::Account;

namespace {
const Account sample{"https://romm.example.com:443", "rmm_made-up", "device-7", "0123456789abcdef0123456789abcdef", 41};
const std::string accountPath = std::string(rb::data_folder()) + "/account.txt";
constexpr std::array<uint8_t, 16> randomA{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 255}, randomB{9};
const std::string idA = "000102030405060708090a0b0c0d0eff";
}  // namespace

TEST(saves_and_loads) {
    MemoryFiles files;
    CHECK(!rb::load_account(files));
    CHECK(rb::save_account(files, sample));
    CHECK(rb::load_account(files) == sample);
    Account other = sample;
    other.origin = "HTTPS://Romm.Example.com/";
    other.token = "with = and spaces";
    other.tokenId = 2147483647;
    CHECK(rb::save_account(files, other));
    other.origin = sample.origin;
    CHECK(rb::load_account(files) == other);
}

TEST(the_typed_address) {
    const std::string path = std::string(rb::data_folder()) + "/address.txt";
    MemoryFiles files;
    CHECK(rb::load_typed_address(files).empty());
    for (const std::string address : {"romm.example.com", "https://Romm.example.com:8443/x", "not an address", "192.0.2.7"})
        CHECK(rb::save_typed_address(files, address) && rb::load_typed_address(files) == address);
    CHECK(files.files.size() == 1 && files.files.contains(path));
    // What isn't kept takes the one before with it.
    for (const std::string& address : {std::string("https://user:password@romm.example.com"), std::string("a\nb"), std::string(),
                                       std::string(70'000, 'x')}) {
        CHECK(rb::save_typed_address(files, "romm.example.com"));
        CHECK(!rb::save_typed_address(files, address) && files.files.empty() && rb::load_typed_address(files).empty());
    }
    for (const char* text : {"", "romm.example.com", "RomMBridge address 1\naddress romm.example.com\n", "RomMBridge address 2\naddress a\nend\n",
                             "RomMBridge address 1\naddress a\x01\nend\n", "RomMBridge address 1\naddress a@b\nend\n"}) {
        files.files[path] = {text, 0, true};
        CHECK(rb::load_typed_address(files).empty());
    }
    CHECK(rb::save_typed_address(files, "romm.example.com"));
    files.failAt = files.calls + 1;
    CHECK(rb::load_typed_address(files).empty() && rb::load_typed_address(files) == "romm.example.com");
    files.failAt = files.calls + 1;
    CHECK(!rb::save_typed_address(files, "other.example.com") && rb::load_typed_address(files).empty());
}

TEST(refuses_bad_values) {
    const auto refused = [](auto change) {
        MemoryFiles files;
        CHECK(rb::save_account(files, sample));
        Account account = sample;
        change(account);
        CHECK(!rb::save_account(files, account));
        CHECK(rb::load_account(files) == sample);
    };
    refused([](Account& a) { a.origin = "romm.example.com"; });
    refused([](Account& a) { a.token = ""; });
    refused([](Account& a) { a.token = "rmm_1\norigin https://evil.example.com:443"; });
    refused([](Account& a) { a.token = "rmm_1\r"; });
    refused([](Account& a) { a.token = std::string("rmm\0_1", 6); });
    refused([](Account& a) { a.deviceId = "device\n"; });
    refused([](Account& a) { a.deviceId = ""; });
    refused([](Account& a) { a.installId = "a\nb"; });
    refused([](Account& a) { a.installId = ""; });
    refused([](Account& a) { a.tokenId = 0; });
    refused([](Account& a) { a.tokenId = -1; });
}

TEST(saves_only_what_it_can_load) {
    MemoryFiles files;
    CHECK(rb::save_account(files, sample));
    Account account = sample;
    account.token.append((64 << 10) - files.files.at(accountPath).data.size(), 'x');
    CHECK(rb::save_account(files, account) && rb::load_account(files) == account);
    Account longer = account;
    longer.token += 'x';
    CHECK(!rb::save_account(files, longer));
    CHECK(rb::load_account(files) == account);
}

TEST(damaged_file_is_no_account) {
    MemoryFiles files;
    CHECK(rb::save_account(files, sample));
    const std::string good = files.files.at(accountPath).data;
    for (size_t length = 0; length < good.size(); ++length) {
        files.write_atomic(accountPath, good.substr(0, length));
        CHECK(!rb::load_account(files));
    }
    const auto damaged = [&](const std::string& from, const std::string& to) {
        std::string text = good;
        text.replace(text.find(from), from.size(), to);
        files.write_atomic(accountPath, text);
        CHECK(!rb::load_account(files));
    };
    damaged("41", "0");
    damaged("41", "-41");
    damaged("41", "41x");
    damaged("41", "4294967337");
    damaged("https://", "https:/");
    damaged("https://", "https://user@");
    damaged("account 1", "account 2");
    damaged("rmm_made-up", "");
    files.write_atomic(accountPath, good + "more\n");
    CHECK(!rb::load_account(files));
    files.write_atomic(accountPath, std::string(5'000'000, 'x'));
    CHECK(!rb::load_account(files));
}

TEST(power_loss_keeps_old_or_new_account) {
    Account next = sample;
    next.token = "rmm_next";
    for (const bool done : {false, true}) {
        MemoryFiles files;
        CHECK(rb::save_account(files, sample));
        files.lastCallDone = done;
        files.losePowerAt = files.calls + 1;
        CHECK(!rb::save_account(files, next));
        CHECK(!rb::load_account(files));
        files.restart();
        CHECK(rb::load_account(files) == (done ? next : sample));
    }
}

TEST(deletes_the_account) {
    MemoryFiles files;
    CHECK(rb::delete_account(files));
    CHECK(rb::save_account(files, sample));
    files.failAt = files.calls + 1;
    CHECK(!rb::delete_account(files));
    CHECK(rb::delete_account(files));
    CHECK(files.files.empty());
}

TEST(install_id_is_made_once) {
    MemoryFiles files;
    CHECK(rb::install_id(files, randomA) == idA);
    CHECK(rb::install_id(files, randomB) == idA);
    CHECK(rb::save_account(files, sample) && rb::delete_account(files));
    CHECK(rb::install_id(files, randomB) == idA);
}

TEST(install_id_problems) {
    MemoryFiles files;
    files.failAt = 1;
    CHECK(rb::install_id(files, randomA) == idA);
    CHECK(files.files.empty());

    CHECK(rb::install_id(files, randomA) == idA);
    CHECK(files.files.size() == 1);
    // An unreadable identifier may be fine the next time, so it is kept.
    files.failAt = files.calls + 1;
    bool unread = false;
    CHECK(rb::install_id(files, randomB, &unread) != idA && unread);
    CHECK(rb::install_id(files, randomB) == idA);

    for (auto& [path, file] : files.files) file.data = "damaged";
    const std::string fresh = rb::install_id(files, randomB);
    CHECK(fresh.size() == 32 && fresh != idA);
    CHECK(rb::install_id(files, randomA) == fresh);
}

TEST_MAIN
