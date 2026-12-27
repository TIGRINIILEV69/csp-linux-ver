// What the fake browser module shares with its test.
#pragma once

#include "webview.h"

#include <QStringList>

struct FakeWeb {
    int prepared = 0;
    int open = 0;
    QStringList calls;
    bridge::WebEvents events;
};
