// The check of the test app before the PS5's launcher puts it into a process.
#include <elf.h>

#include <cstring>

#include "../ps5/launcher/whole_elf.h"
#include "check.hpp"
#include "probe_tools.hpp"

static bool whole(const std::string& data) { return is_whole_elf(reinterpret_cast<const uint8_t*>(data.data()), data.size()) != 0; }

TEST(only_a_whole_elf_is_taken) {
    const std::string own = content("/proc/self/exe");
    CHECK(whole(own));
    CHECK(!whole("") && !whole(own.substr(0, 10)) && !whole(own.substr(0, sizeof(Elf64_Ehdr))));
    CHECK(!whole(own.substr(0, own.size() / 2)) && !whole(own.substr(0, own.size() - 1)));  // its section headers are at the end
    std::string other = own;
    other[0] = 'E';
    CHECK(!whole(other));
    other = own;
    other[EI_CLASS] = ELFCLASS32;
    CHECK(!whole(other));
}

TEST(a_part_outside_the_file_is_noticed) {
    std::string data(1000, '\0');
    Elf64_Ehdr head{};
    std::memcpy(head.e_ident, ELFMAG, SELFMAG);
    head.e_ident[EI_CLASS] = ELFCLASS64;
    head.e_phoff = sizeof head;
    head.e_phentsize = sizeof(Elf64_Phdr);
    head.e_phnum = 1;
    const auto with = [&](uint64_t offset, uint64_t size) {
        Elf64_Phdr part{};
        part.p_offset = offset;
        part.p_filesz = size;
        std::memcpy(data.data(), &head, sizeof head);
        std::memcpy(data.data() + sizeof head, &part, sizeof part);
        return whole(data);
    };
    CHECK(with(500, 500) && with(1000, 0));
    CHECK(!with(500, 501) && !with(1001, 0) && !with(500, UINT64_MAX - 100));
    head.e_phnum = 0;
    CHECK(!with(500, 500));
}

TEST_MAIN
