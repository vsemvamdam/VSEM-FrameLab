#pragma once
#include "lab.hpp"
namespace lab {
enum Action {
    Rec = 1,
    Review,
    AB,
    Check,
    Lang,
    Open,
    Sample,
    Profile,
    Pick,
    Record,
    Detail,
    Hot,
    Second,
    Save,
    Export,
    Clip,
    ZoomIn,
    ZoomOut,
    ZoomFit,
    Next,
    Prev,
    ExcludeRange,
    Settings,
    AddA,
    AddB,
    Tags,
    ClearAB,
    RemoveSession,
    Refresh,
    Manage,
    Active,
    ShowDisplay,
    ViewCard,
    Context,
    Chart,
    Row = 100
};
struct Hit {
    int id;
    float x, y, w, h;
};
struct Paint {
    virtual void box(float, float, float, float, unsigned, float) = 0;
    virtual void line(float, float, float, float, unsigned, float) = 0;
    virtual void text(float, float, float, float, string, float, unsigned, int = 400, int = 0) = 0;
    virtual ~Paint() = default;
};
struct View {
    int page = Rec, focus = 0, hover = 0;
    bool context = false, en = false, cs = true, full = false, hot = false, capturing = false, waiting = false,
         second = false, shown = false, working = false;
    string target = "cs2.exe", status, clock = "00:00", folder, loadInfo, source;
    vector<string> info;
    shared_ptr<Run> run;
    Result result, display;
    vector<Frame> live;
    Evidence ev;
    size_t sel = 0;
    double zoom = 1, center = 0, lo = 0, hi = 1;
    vector<Hit> hits;
    vector<shared_ptr<Run>> a, b;
    Condition ca, cb;
    double warmup = 0, length = 0;
    Comparison diff;
    string tr(string ru, string us) const { return en ? us : ru; }
    void select(size_t index) {
        sel = index < result.peaks.size() ? index : 0;
        if (run && !result.peaks.empty()) {
            center = run->frames[result.peaks[sel].peak].t;
            ev = evidence(*run, result, sel);
        } else {
            ev = {};
            center = 0;
        }
    }
    void assign(shared_ptr<Run> r) {
        run = r;
        result = analyze(*run);
        display = analyze(*run, 0, MaxTime, true);
        zoom = 1;
        context = false;
        shown = false;
        select(0);
        page = Review;
    }
    int hit(float x, float y) const {
        for (auto i = hits.rbegin(); i != hits.rend(); ++i)
            if (x >= i->x && x < i->x + i->w && y >= i->y && y < i->y + i->h)
                return i->id;
        return 0;
    }
    void draw(Paint &);
};
} // namespace lab
