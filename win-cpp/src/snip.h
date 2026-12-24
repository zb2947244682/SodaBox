#pragma once
#include "base.h"
struct Mark {
    int kind;
    P a, b;
    UINT color;
    wstring text;
    float size = 0;
    float extent = 0;
    vector<P> trail;
};
void drawMark(Canvas&, const Mark&);
Pic crop(const Pixels&, RECT, const vector<Mark>&, float dpi);
