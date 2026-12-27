// Takes the place of csp-bridge-web.so, so that the pages around the browser can be tested without Qt WebEngine.
#include "fake_web.h"

namespace {

FakeWeb web;

class FakeView : public bridge::WebView {
public:
    explicit FakeView(const bridge::WebEvents &events) : view(new QWidget)
    {
        ++web.open;
        web.events = events;
    }
    ~FakeView() override
    {
        --web.open;
        web.events = {};
        delete view;
    }
    QWidget *widget() override { return view; }
    void load(const QUrl &url) override { web.calls += "load " + url.toString(); }
    void back() override { web.calls += "back"; }
    void forward() override { web.calls += "forward"; }
    void reload() override { web.calls += "reload"; }

private:
    QWidget *view;
};

} // namespace

extern "C" Q_DECL_EXPORT const char *const csp_bridge_web_version = BRIDGE_VERSION;

extern "C" Q_DECL_EXPORT void csp_bridge_web_prepare()
{
    ++web.prepared;
}

extern "C" Q_DECL_EXPORT bridge::WebView *csp_bridge_web_create(const bridge::WebEvents &events)
{
    return new FakeView(events);
}

extern "C" Q_DECL_EXPORT FakeWeb *fake_web()
{
    return &web;
}
