#include "presentersession.h"

using Session = NearlinePresenter::Session;

int main()
{
    using O = Session::Output;
    using A = Session::Action;
    using C = Session::Cover;
    Session s;
    const auto revision = [&] { return s.state().revision; };
    if (s.installDeck(5) || s.apply(revision(), A::Start)) return 1;
    s.open(C::White);
    if (s.state().output != O::Cover || s.canExposePage(0) || s.installDeck(513)) return 2;
    if (!s.installDeck(5) || !s.apply(revision(), A::SelectPreview, 3) || s.canExposePage(3)) return 3;
    const auto previewRevision = revision();
    if (!s.apply(previewRevision, A::Start) || !s.canExposePage(3) || s.canExposePage(0)) return 4;
    if (s.apply(previewRevision, A::Jump, 4) || s.apply(revision(), A::Jump, -1)) return 5;
    if (!s.apply(revision(), A::Pause, -1, C::Slate) || s.canExposePage(3)
            || s.state().audience != 3 || s.state().cover != C::Slate) return 6;
    if (!s.apply(revision(), A::SelectPreview, 4) || s.canExposePage(4)
            || s.apply(revision(), A::Start)) return 7;
    if (!s.apply(revision(), A::Resume) || !s.canExposePage(3) || s.state().preview != 3) return 8;
    if (!s.apply(revision(), A::EndCovered) || s.state().output != O::Cover
            || s.canExposePage(3) || s.state().pages) return 9;
    if (!s.installDeck(2) || s.canExposePage(0)) return 10;
    s.close();
    if (s.state().output != O::Closed || s.apply(revision(), A::Start)) return 11;
}
