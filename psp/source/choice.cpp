#include "choice.hpp"

#include <algorithm>
#include <array>
#include <new>
#include <string_view>

void Choice::use(int id) {
    const std::vector<Connection> saved = console_.saved();
    const auto one = std::ranges::find(saved, id, &Connection::id);
    if (id == 0 || one == saved.end()) {
        id_ = 0;
        network_.clear();
        return;
    }
    network_ = one->network.empty() ? one->name : one->network;
    id_ = id;
}

void Choice::find() {
    std::array<char, 16> text;
    size_t got = 0;
    const rb::FileResult result = files_.read(path_, 0, text.data(), text.size(), got);
    if (result == rb::FileResult::Failed) console_.log("FAIL the choice of the connection can't be read", 0);
    inFile_ = result == rb::FileResult::Ok ? connection_in(std::string_view(text.data(), got)) : 0;
    use(inFile_);
    console_.log("Wi-Fi connection chosen before, 0 is none:", id_);
}

void Choice::choose(bool joined) {
    int id = id_;
    if (joined) {
        const Connection now = console_.joined();
        if (const int found = find_connection(console_.saved(), now.name, now.network); found != 0) id = found;
        else console_.log("Wi-Fi: the joined connection isn't among the saved ones, kept:", id);
    }
    use(id);  // the player can have deleted it there
}

void Choice::save() noexcept {
    if (id_ == 0 || id_ == inFile_) return;
    bool saved = false;
    try {
        saved = files_.write_atomic(path_, connection_file(id_));
    } catch (const std::bad_alloc&) {
    }
    if (saved) inFile_ = id_;
    else console_.log("FAIL the choice of the connection wasn't saved, it was:", id_);
}
