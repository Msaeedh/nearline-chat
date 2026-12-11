#pragma once

#include <optional>

namespace NearlinePresenter {

// Permanent audience state is distinct from the presenter's private preview.
// All network navigation is compared with the state revision so a reconnect or
// a duplicated command cannot silently jump to the wrong page.
class Session {
public:
    enum class Output { Closed, Cover, Live };
    enum class Cover { Black, White, Slate };
    enum class Action { SelectPreview, Start, Jump, Pause, Resume, EndCovered };

    struct State {
        Output output = Output::Closed;
        Cover cover = Cover::Black;
        int pages = 0;
        int preview = -1;
        int audience = -1;
        unsigned long long revision = 0;
    };

    State state() const { return state_; }

    void open(Cover cover)
    {
        state_ = {Output::Cover, cover, 0, -1, -1, state_.revision + 1};
    }

    bool installDeck(int pages)
    {
        if (state_.output != Output::Cover || pages < 1 || pages > 512) return false;
        state_ = {Output::Cover, state_.cover, pages, 0, -1, state_.revision + 1};
        return true;
    }

    bool apply(unsigned long long revision, Action action, int page = -1, Cover cover = Cover::Black)
    {
        if (revision != state_.revision || state_.output == Output::Closed) return false;
        switch (action) {
        case Action::SelectPreview:
            if (!validPage(page)) return false;
            state_.preview = page;
            break;
        case Action::Start:
            if (state_.output != Output::Cover || state_.audience >= 0 || !validPage(state_.preview)) return false;
            state_.audience = state_.preview;
            state_.output = Output::Live;
            break;
        case Action::Jump:
            if (state_.output != Output::Live || !validPage(page)) return false;
            state_.audience = state_.preview = page;
            break;
        case Action::Pause:
            if (state_.output != Output::Live) return false;
            state_.cover = cover;
            state_.output = Output::Cover;
            break;
        case Action::Resume:
            if (state_.output != Output::Cover || !validPage(state_.audience)) return false;
            state_.preview = state_.audience;
            state_.output = Output::Live;
            break;
        case Action::EndCovered:
            open(cover);
            return true;
        }
        ++state_.revision;
        return true;
    }

    void close() { state_ = {Output::Closed, Cover::Black, 0, -1, -1, state_.revision + 1}; }

    bool canExposePage(int page) const
    {
        return state_.output == Output::Live && validPage(page) && state_.audience == page;
    }

private:
    bool validPage(int page) const { return page >= 0 && page < state_.pages; }
    State state_;
};
}
