#pragma once
#include <M5Cardputer.h>

#include <controller.h>

struct Snapshot {
    Song song;
    ViewState view;
    bool playing;
    int playStep;
};

void drawUi(M5Canvas &canvas, const Snapshot &s, uint32_t now);
