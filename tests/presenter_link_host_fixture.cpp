#include "presenterhost.h"

namespace NearlinePresenter {

// A covered/live fake output lets the paired Presentation Link run through
// the production transport on Linux without a real Windows display or PDF UI.
class OutputWindow {};

Host::Host(QObject *parent) : QObject(parent) {}
Host::~Host() = default;
bool Host::available() const { return true; }
QVariantList Host::outputs() const { return {}; }
bool Host::opened() const { return session_.state().output != Session::Output::Closed; }
bool Host::ready() const { return opened(); }
bool Host::busy() const { return false; }
bool Host::live() const { return session_.state().output == Session::Output::Live; }
bool Host::stageTransferred(StagedPdf) { return false; }
bool Host::requestThumbnail(const QString &, int, std::function<void(QUrl)>) { return false; }
bool Host::openOutput(const QString &, int) {
    session_.open(Session::Cover::Black);
    emit changed();
    return true;
}
void Host::stage(const QUrl &) { session_.installDeck(3); emit changed(); }
void Host::previewPage(int page) { session_.apply(revision(), Session::Action::SelectPreview, page); emit changed(); }
void Host::start() { session_.apply(revision(), Session::Action::Start); emit changed(); }
void Host::jump(int page) { session_.apply(revision(), Session::Action::Jump, page); emit changed(); }
void Host::pause(int) { session_.apply(revision(), Session::Action::Pause); emit changed(); }
void Host::resume() { session_.apply(revision(), Session::Action::Resume); emit changed(); }
void Host::endCovered(int) { session_.apply(revision(), Session::Action::EndCovered); emit changed(); }
void Host::closeOutput() { session_.close(); emit changed(); }

}
