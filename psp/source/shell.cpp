#include "shell.hpp"

#include "qrcodegen.h"

using layout::Piece;

bool Shell::start(std::string regular, std::string bold) {
    whole_ = true;
    if (!fonts_.start(std::move(regular), std::move(bold))) return false;
    fonts_.prepare();
    return true;
}

void Shell::set_logo(std::string_view file) { logo_ = decode_icon(file, {20, 20}); }

Rect changed_area(const std::vector<Piece>& before, const std::vector<Piece>& now) {
    if (before == now) return {};
    Rect area;
    std::vector<bool> kept(before.size());
    // Only pieces that stay in their order are kept, because in another one they cover each other in another way.
    size_t from = 0;
    for (const Piece& piece : now) {
        size_t at = from;
        while (at < before.size() && before[at] != piece) ++at;
        if (at < before.size()) {
            kept[at] = true;
            from = at + 1;
        } else {
            area = around(area, piece.box);
        }
    }
    for (size_t i = 0; i < before.size(); ++i)
        if (!kept[i]) area = around(area, before[i].box);
    return both(grown(area, 1), {0, 0, screenWidth, screenHeight});  // a letter can stand out by a pixel
}

void Shell::ask_for_pictures(const rb::View& view, int64_t milliseconds) {
    std::erase_if(later_, [&](const auto& one) { return milliseconds >= one.second; });
    for (auto& [wanted, pictures, later] : decoder_.take()) {
        if (later) later_.emplace_back(std::move(wanted), milliseconds + memoryPause);
        else (wanted.icon ? icons_ : covers_).put(std::move(wanted.name), std::move(pictures));
    }
    std::vector<Wanted> wanted;
    const rb::View& page = view.under.empty() ? view : view.under.front();
    for (const rb::Tile& tile : page.tiles)
        if (tile.iconReady && !icons_.find(tile.icon)) wanted.push_back({tile.icon, true});
    const size_t at = page.kind == rb::Kind::Game ? 0 : page.cursor < 0 || page.asList ? page.cells.size() : static_cast<size_t>(page.cursor);
    const rb::Cell* cell = at < page.cells.size() ? &page.cells[at] : nullptr;
    if (const std::string& name = cell ? cell->cover : std::string(); name != cover_) {
        cover_ = name;
        coverSince_ = milliseconds;
    }
    if (cell && cell->coverReady && !covers_.find(cover_) && milliseconds - coverSince_ >= coverPause) wanted.push_back({cover_, false});
    std::erase_if(wanted, [&](const Wanted& one) { return std::ranges::contains(later_, one, &std::pair<Wanted, int64_t>::first); });
    decoder_.want(std::move(wanted));
}

bool Shell::draw(const rb::View& view, layout::Around around, int64_t milliseconds) {
    ask_for_pictures(view, milliseconds);
    const bool waits = view.waiting || (!view.under.empty() && view.under.front().waiting);
    around.dots = waits ? static_cast<int>(milliseconds / 400 % 3) + 1 : 3;
    const layout::Shown shown = {[&](const std::string& name) { return covers_.find(name); },
                                 [&](const std::string& name) { return icons_.find(name); }, static_cast<bool>(logo_)};
    std::vector<Piece> now = layout::pieces(view, around, fonts_, shown);
    const Rect area = whole_ ? Rect{0, 0, screenWidth, screenHeight} : changed_area(pieces_, now);
    if (area.empty()) return false;
    whole_ = true;  // until all is drawn
    for (const Piece& piece : now)
        if (!both(grown(piece.box, 1), area).empty()) paint(piece, area);
    pieces_ = std::move(now);
    drawn_ = area;
    whole_ = false;
    return true;
}

void Shell::paint(const Piece& piece, const Rect& area) {
    canvas_.clip(area);
    const Rect& box = piece.box;
    const auto picture = [&](const Picture& one, bool transparent) {
        if (one.width == box.w && one.height == box.h) canvas_.picture(box.x, box.y, box.w, box.h, one.pixels.data(), transparent, piece.faint);
    };
    switch (piece.kind) {
        case Piece::Kind::Fill: return canvas_.fill(box, piece.color);
        case Piece::Kind::Round: return canvas_.round(box, piece.radius, piece.color);
        case Piece::Kind::Text: return fonts_.draw(canvas_, box, piece.style, piece.color, piece.text, area);
        case Piece::Kind::Mark: return canvas_.symbol(box, piece.symbol, piece.color);
        case Piece::Kind::Dim: return canvas_.dim(box, piece.color, 0xB4);
        case Piece::Kind::Logo: return picture(logo_, true);
        case Piece::Kind::Qr: return paint_qr(piece, area);
        case Piece::Kind::Cover:
            if (const Pictures* found = covers_.find(piece.text)) picture(found->large, false);
            return;
        case Piece::Kind::SmallCover:
            if (const Pictures* found = covers_.find(piece.text)) picture(found->small, false);
            return;
        case Piece::Kind::Icon:
            if (const Pictures* found = icons_.find(piece.text)) picture(found->small, true);
            return;
    }
}

void Shell::paint_qr(const Piece& piece, const Rect& area) {
    if (piece.text != qrText_) {
        std::vector<uint8_t> code(qrcodegen_BUFFER_LEN_MAX), work(qrcodegen_BUFFER_LEN_MAX);
        if (!qrcodegen_encodeText(piece.text.c_str(), work.data(), code.data(), qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                                  qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
            code.clear();
        qr_ = std::move(code);
        qrText_ = piece.text;
    }
    if (qr_.empty()) return;  // the address and the code beside it are enough
    constexpr int border = 4;  // white squares around it
    const int size = qrcodegen_getSize(qr_.data()), square = piece.box.w / (size + 2 * border);
    if (square < 1) return;
    canvas_.clip(area);
    canvas_.fill(piece.box, layout::white);
    const int x = piece.box.x + (piece.box.w - size * square) / 2, y = piece.box.y + (piece.box.h - size * square) / 2;
    for (int row = 0; row < size; ++row)
        for (int column = 0; column < size; ++column)
            if (qrcodegen_getModule(qr_.data(), column, row)) canvas_.fill({x + column * square, y + row * square, square, square}, solid(0));
}

size_t Shell::bytes() const {
    size_t bytes = fonts_.bytes() + covers_.bytes() + icons_.bytes() + logo_.pixels.size() * sizeof(Pixel) + qr_.capacity();
    for (const Piece& piece : pieces_) bytes += sizeof piece + (piece.text.capacity() > 15 ? piece.text.capacity() : 0);
    return bytes;
}
