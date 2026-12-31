// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Host test of the iDrive plugin's reverse gear (hmiapp/cp_app.cpp, its own code with BMW's framework stubbed): in R the
// camera has the screen, whatever came before. The service is played here: the state file and the FIFO of cp_contract.hpp.
#include "../../hmiapp/cp_app.cpp"

#include <string>

namespace bmw {
template <> BasicString<unsigned short>::BasicString(const unsigned short* s) : m_data(const_cast<unsigned short*>(s)) {}
template <> BasicString<unsigned short>::~BasicString() {}
template <> BasicString<char>::~BasicString() {}
TextID::TextID(unsigned id) : m_id(id), m_type(0) {}
ImageID::ImageID(unsigned id) : m_id(id), m_type(0) {}
PluginApp::PluginApp(IDispatcher&, BasicString<char>, unsigned, unsigned, RHMIInterfaceVersion, const Bundle&,
                     const Bundle&) {}
void PluginApp::triggerEvent(unsigned) {}
void PluginApp::updateModel(unsigned, const TextID&) {}
void PluginApp::updateModel(unsigned, const ImageID&) {}
void PluginApp::updateModel(unsigned, bool) {}
bool PluginApp::onInit() { return true; }
void PluginApp::onFinalize() {}
}  // namespace bmw

namespace entrycp {
namespace app {
void alog(const char*, ...) {}
void makeRunnable(AppRunnable&, void (*)(void*)) {}
void postRunnable(bmw::PluginApp*, AppRunnable&, unsigned) {}
void addAction(bmw::PluginApp*, unsigned, ActionStub) {}
void addStateHandler(bmw::PluginApp*, unsigned, unsigned, ActionStub) {}
void addCdsHandler(bmw::PluginApp*, const char*, CdsStub) {}
bool g_parcel = false;
bool parcelBool(const bmw::Parcel&) { return g_parcel; }
void narrow(const bmw::BasicString<unsigned short>& v, char* text, size_t cap) {
    size_t n = 0;
    for (; v.raw()[n] && n < cap - 1; ++n) {
        text[n] = static_cast<char>(v.raw()[n]);
    }
    text[n] = 0;
}
bmw::PluginApp* newPluginApp(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&,
                             const PluginAppHooks&, void**) { return nullptr; }
void deletePluginApp(void*) {}

namespace {
int g_fifo = -1, g_failed = 0;
char g_storage[bmw::kPluginAppStorage];

void state(const char* word) {  // the service's state file, then the plugin's poll
    FILE* f = fopen(contract::kState, "w");
    if (f) {
        fprintf(f, "%s\n", word);
        fclose(f);
    }
    statusRun(nullptr);
}
void cds(bool (*handler)(void*, const bmw::BasicString<unsigned short>&), const std::string& text) {
    unsigned short u[64] = {0};
    for (size_t i = 0; i < text.size() && i < 63; ++i) {
        u[i] = static_cast<unsigned char>(text[i]);
    }
    handler(nullptr, bmw::BasicString<unsigned short>(u));
}
void gear(const char* g) { cds(&onGearChanged, g); }
void speed(const char* kmh) { cds(&onSpeedChanged, std::string("{\"speedActual\":") + kmh + "}"); }
void screen(const char* n) { cds(&onScreenChanged, std::string("{\"graphicalContext\":{\"visibleContext\":") + n + "}}"); }
void blank(bool on) {
    g_parcel = on;
    onBlankVisible(nullptr, *reinterpret_cast<const bmw::Parcel*>(g_storage));
}
void session(bool on) {  // a session reads the FIFO, or none does
    if (g_fifo >= 0) {
        close(g_fifo);
    }
    g_fifo = on ? open(contract::kControl, O_RDWR | O_NONBLOCK) : -1;
}
void expect(const char* what, const std::string& want) {  // the commands since the last look
    char b[256];
    const ssize_t n = g_fifo >= 0 ? read(g_fifo, b, sizeof(b)) : 0;
    std::string got(b, n > 0 ? n : 0);
    for (size_t i = 0; i < got.size(); ++i) {
        if (got[i] == '\n') {
            got[i] = ' ';
        }
    }
    const bool ok = got == want;
    g_failed += !ok;
    printf("%s %s: \"%s\"%s\n", ok ? "ok  " : "FAIL", what, got.c_str(), ok ? "" : (" expected \"" + want + "\"").c_str());
}
void fresh(bool withSession) {
    session(false);
    g_gear = -1000;
    g_reverse = false;
    g_viewClosed = false;
    g_screen = -1000;
    g_blankVisible = false;
    g_lastState[0] = '\0';
    session(withSession);
    state(withSession ? "shown" : "idle");
    expect("  start", "");
}
}  // namespace

int run() {
    mkdir("/tmp/entry-carplay", 0755);
    if (mkfifo(contract::kControl, 0600) && errno != EEXIST) {
        perror(contract::kControl);
        return 1;
    }
    g_runApp = reinterpret_cast<bmw::PluginApp*>(g_storage);
    g_initTime = monoSeconds();

    puts("R and back");
    fresh(true);
    gear("2");
    expect("into R", "reverse ");
    state("hidden");
    speed("20");
    expect("still in R", "");
    gear("1");
    speed("12");
    expect("out of R, 12 km/h", "");
    speed("13");
    expect("out of R, 13 km/h", "drive ");
    state("shown");
    expect("CarPlay back", "");

    puts("R before the session");
    fresh(false);
    gear("2");
    session(true);
    state("starting");
    expect("starting", "");
    state("shown");
    expect("CarPlay on the screen in R", "reverse ");

    puts("R, D, CarPlay brought back with the controller below 12 km/h, R again");
    fresh(true);
    gear("2");
    state("hidden");
    gear("1");
    speed("6");
    state("shown");
    expect("before the second R", "reverse ");
    gear("2");
    expect("the second R", "reverse ");

    puts("the iPhone sets its picture up again in R");
    fresh(true);
    gear("2");
    state("hidden");
    expect("into R", "reverse ");
    state("shown");
    expect("shown again in R", "reverse ");

    puts("PDC button: the view closed by hand out of R, standing (screen 693)");
    fresh(true);
    gear("2");
    screen("692");
    state("hidden");
    expect("into R", "reverse ");
    screen("693");
    expect("693 in R: the camera first", "");
    screen("692");
    gear("1");
    expect("D, view still open", "");
    screen("693");
    expect("view closed", "drive ");
    screen("50");
    expect("once only", "");

    puts("PDC button while still in R, then D");
    fresh(true);
    gear("2");
    screen("692");
    screen("693");
    expect("into R", "reverse ");
    gear("1");
    expect("out of R", "drive ");

    puts("R again after a closed view forgets it");
    fresh(true);
    gear("2");
    screen("693");
    gear("2");
    screen("692");
    expect("into R", "reverse ");
    gear("1");
    expect("view open again", "");

    puts("the blank page on the screen again");
    fresh(true);
    blank(true);
    gear("2");
    blank(false);
    expect("into R", "reverse ");
    blank(true);
    expect("still in R", "");
    blank(false);
    gear("1");
    expect("D, camera still up", "");
    blank(true);
    expect("back on the blank page", "drive ");

    puts("no reverse: PDC view in D changes nothing");
    fresh(true);
    screen("692");
    screen("693");
    blank(true);
    expect("nothing sent", "");

    session(false);
    unlink(contract::kControl);
    unlink(contract::kState);
    printf("test_reverse: %s\n", g_failed ? "FAILED" : "ok");
    return g_failed ? 1 : 0;
}
}  // namespace app
}  // namespace entrycp

int main() { return entrycp::app::run(); }
