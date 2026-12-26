#include "preview.hpp"

namespace rb::preview {

int Screens::rows() const {
    switch (page_) {
        case Page::Library: return games_;
        case Page::Downloads: return count_;
        case Page::Settings: return method_ == Method::Stream ? 1 : 2;
        default: return 0;
    }
}

bool Screens::queued(int game) const {
    for (int i = 0; i < count_; ++i)
        if (queue_[i].game == game) return true;
    return false;
}

Choice Screens::for_game(int game) const {
    for (int i = 0; i < count_; ++i)
        if (queue_[i].game == game) return queue_[i];
    return {game, method_, method_ == Method::SaveFirst && keep_};
}

void Screens::open(Page page) {
    page_ = page;
    menu_ = true;
    details_ = false;
    row_ = 0;
}

bool Screens::press(Key key) {
    if (key == Key::Options) {
        open(Page::Downloads);
        return false;
    }
    if (key == Key::Circle || key == Key::Left) {
        if (details_) details_ = false;
        else if (!menu_) menu_ = true;
        else if (key == Key::Circle) {
            if (page_ == Page::Home) return true;
            open(Page::Home);
        }
        return false;
    }
    const int step = key == Key::Up ? -1 : key == Key::Down ? 1 : 0;
    if (menu_) {
        const int next = static_cast<int>(page_) + step;
        if (step && next >= 0 && next <= static_cast<int>(Page::Settings)) open(static_cast<Page>(next));
        if (key == Key::Cross || key == Key::Right) {
            if (page_ == Page::Home) open(Page::Library);
            if (rows()) menu_ = false;
        }
    } else if (details_) {
        if (key == Key::Cross && !queued(row_)) {
            queue_[count_] = for_game(row_);
            ++count_;
            details_ = false;
        }
    } else if (step) {
        if (row_ + step >= 0 && row_ + step < rows()) row_ += step;
    } else if (key == Key::Cross) {
        switch (page_) {
            case Page::Library: details_ = true; break;
            case Page::Downloads:
                for (int i = row_ + 1; i < count_; ++i) queue_[i - 1] = queue_[i];
                --count_;
                if (!count_) menu_ = true;
                else if (row_ >= count_) --row_;
                break;
            case Page::Settings:
                if (row_ == 0) method_ = method_ == Method::Stream ? Method::SaveFirst : Method::Stream;
                else keep_ = !keep_;
                break;
            default: break;
        }
    }
    return false;
}

}  // namespace rb::preview
