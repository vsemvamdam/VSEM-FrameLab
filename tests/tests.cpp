#include "lab.hpp"
#include <iostream>
#include <random>
using namespace lab;
static int checks = 0;
#define REQUIRE(x)                                                                                                     \
    do {                                                                                                               \
        ++checks;                                                                                                      \
        if (!(x)) {                                                                                                    \
            cerr << "FAIL line " << __LINE__ << " " << #x << endl;                                                     \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
Run synth(double dt, int n, int spike = -1, double delay = 32) {
    Run r;
    double t = 0;
    for (int i = 0; i < n; i++) {
        auto m = i == spike ? delay : dt;
        t += m;
        r.frames.push_back({t, m});
    }
    return r;
}
template <class F> bool fails(F f) {
    try {
        f();
        return false;
    } catch (const exception &) {
        return true;
    }
}
#ifdef _WIN32
int wmain()
#else
int main()
#endif
{
    auto r = synth(2, 1000, 500);
    auto z = analyze(r);
    REQUIRE(z.s.n == 1000);
    REQUIRE(abs(z.s.avg - 1000 / 2.03) < 1e-9);
    REQUIRE(z.s.low == 200);
    REQUIRE(z.s.low01 == 31.25);
    REQUIRE(z.s.p99 == 2 && z.s.p999 == 2 && z.peaks.size() == 1 && z.s.excess == 30);
    cout << summary(r, z, true) << "\n";
    for (double rate : {60., 144., 240., 360., 540., 1000.}) {
        auto smooth = synth(1000 / rate, 2000);
        REQUIRE(analyze(smooth).peaks.empty());
        auto spike = synth(1000 / rate, 2000, 900, 105);
        auto out = analyze(spike);
        REQUIRE(out.peaks.size() == 1 && out.peaks[0].hang);
    }
    for (auto v : {8., 16., 33., 100., 3000.}) {
        auto hit = analyze(synth(2, 1000, 500, v));
        REQUIRE(hit.peaks.size() == 1 && hit.peaks[0].hang == (v >= 100));
    }
    auto paused = analyze(synth(2, 1000, 500, 6000));
    REQUIRE(paused.peaks.empty() && paused.s.ignored == 1);
    auto step = synth(2, 1200);
    double t = 0;
    for (int i = 0; i < 1200; i++) {
        auto &f = step.frames[i];
        f.ms = i < 500 ? 2. : 16.67;
        f.t = t += f.ms;
    }
    REQUIRE(analyze(step).peaks.empty());
    for (unsigned flag : {Gap, Hidden, Exclude, Generated, Repeat, Reset}) {
        auto u = r;
        u.frames[500].flags = flag;
        REQUIRE(analyze(u).peaks.empty());
    }
    auto discarded = r;
    for (size_t i = 0; i < discarded.frames.size(); ++i) {
        auto &frame = discarded.frames[i];
        frame.stream = 2;
        frame.shown = 4;
        if (i % 2 == 0)
            frame.flags |= Dropped;
    }
    REQUIRE(analyze(discarded).s.n == 1000 && analyze(discarded).s.discard == 500);
    REQUIRE(analyze(discarded).peaks.size() == 1);
    auto displayed = analyze(discarded, 0, MaxTime, true);
    REQUIRE(displayed.s.n == 500 && displayed.peaks.empty());
    discarded.axis = CPU;
    REQUIRE(analyze(discarded).s.n == 500);
    auto u = r;
    u.frames[500].mode = 1;
    REQUIRE(analyze(u).peaks.empty());
    u = r;
    u.frames[500].stream = 2;
    REQUIRE(analyze(u).peaks.empty());
    u = r;
    u.frames[505].ms = 40;
    auto m = analyze(u);
    REQUIRE(m.peaks.size() == 1 && m.peaks[0].peak == 505);
    u = r;
    u.frames[500].shown = 17;
    REQUIRE(analyze(u, 0, MaxTime, true).s.worst == 17);
    auto dem = demo();
    auto d = analyze(dem);
    REQUIRE(d.peaks.size() == 3 && d.peaks[0].repeating);
    auto e = evidence(dem, d, 0);
    REQUIRE(e.lead == Ready && e.controls == 20 && e.value[Mark]);
    REQUIRE(card(r, z, 0).find("Причина не установлена") != string::npos);
    dem.lost = 1;
    REQUIRE(evidence(dem, d, 0).lead == -1);
    dem.lost = 0;
    stringstream js;
    writeJson(js, dem, d);
    auto back = readJson(js);
    REQUIRE(analyze(back).peaks.size() == 3 && back.signals.size() == dem.signals.size());
    stringstream csv;
    writeCsv(csv, dem, d);
    REQUIRE(analyze(readCsv(csv)).peaks.size() == 3);
    auto impaired = dem;
    impaired.lost = 7;
    impaired.invalid = 2;
    impaired.cfg.factor = 3.1;
    stringstream quality;
    writeCsv(quality, impaired, analyze(impaired));
    auto imported = readCsv(quality);
    REQUIRE(imported.lost == 7 && imported.invalid == 2);
    REQUIRE(imported.hasDetector && imported.cfg == impaired.cfg);
    REQUIRE(evidence(imported, analyze(imported), 0).lead == -1);
    stringstream mixed("PresentMs,Flags,Axis,Demo\n2,0,0,0\n2,0,1,0\n");
    REQUIRE(fails([&] { readCsv(mixed); }));
    auto legacy = dem;
    legacy.frames[0].flags |= Gap;
    REQUIRE(incomplete(legacy));
    REQUIRE(evidence(legacy, analyze(legacy), 0).lead == -1);
    string input =
        "\xef\xbb\xbf\"Application\",ProcessID,SwapChainAddress,TimeInSeconds,msBetweenPresents,Dropped\n\"=cmd, "
        "C:\\QA_ONLY\\SECRET\",897654,0xCAFED00D,0.002,2,0\r\napp,42,99,0.002,NA,0\napp,42,99,0.004,2,1\n";
    stringstream in(input);
    auto x = readCsv(in);
    REQUIRE(x.invalid == 1 && x.frames.size() == 2 && (x.frames[1].flags & Gap) && (x.frames[1].flags & Dropped));
    stringstream safe;
    auto zz = analyze(x);
    writeJson(safe, x, zz);
    writeCsv(safe, x, zz);
    safe << card(x, zz, 0);
    for (auto str : {"SECRET", "=cmd", "897654", "CAFED00D", "QA_ONLY"})
        REQUIRE(safe.str().find(str) == string::npos);
    stringstream multi(input);
    REQUIRE(readCsv(multi, 0, 897654).frames.size() == 1);
    stringstream semi("FrameTimeUs;FrameType\n2800;Application\n5500;AMD AFMF\n");
    auto v = readCsv(semi);
    REQUIRE(v.axis == CPU && abs(analyze(v).s.med - 2.8) < 1e-6);
    auto parseCsv = [](const string &text, double hz = 0.) {
        stringstream source(text);
        return readCsv(source, hz);
    };
    // v1 keeps relative seconds even with --qpc_time. Dropped Presents still have a start.
    auto v1 = parseCsv("Application,ProcessID,SwapChainAddress,Dropped,TimeInSeconds,msInPresentAPI,"
                       "msBetweenPresents,msBetweenDisplayChange,msUntilRenderStart,msGPUActive,QPCTime\n"
                       "game.exe,42,0x01,0,1.002,0.1,2,4,0.25,1.5,100020000\n"
                       "game.exe,42,0x01,1,1.004,0.1,2,0,0.5,1.25,100040000\n"
                       "game.exe,42,0x01,0,1.012,0.1,2,8,0.5,1.25,100120000\n");
    REQUIRE(v1.axis == Present && v1.frames.size() == 3 && analyze(v1).s.n == 2);
    REQUIRE(v1.frames[0].gpu == 1.5 && v1.frames[0].queue == .25 && v1.frames[0].shown == 4);
    REQUIRE((v1.frames[1].flags & Dropped) && (v1.frames[2].flags & Gap) && abs(v1.frames[2].t - 12) < 1e-8);
    string compact = "QPCTime,msBetweenPresents\n100020000,2\n100100000,2\n";
    REQUIRE(parseCsv(compact, 10000000).frames[1].t == 10);
    REQUIRE(parseCsv(compact).frames[1].t == 4);
    auto v1Seconds = parseCsv("QPCTime,msBetweenPresents\n10.002,2\n10.010,2\n", 10000000);
    REQUIRE(abs(v1Seconds.frames[1].t - 10) < 1e-8);
    auto v1Date = parseCsv("TimeInSeconds,msBetweenPresents\n2025-1-1 1:02:03.000000000,2\n");
    REQUIRE(v1Date.frames[0].t == 2);
    // PresentMon 2.3.1 default metrics include both Present and CPU timestamps.
    auto standard = parseCsv("TimeInMs,MsBetweenPresents,CPUStartTimeInMs,MsBetweenAppStart\n"
                             "100,2,88,12\n102,2,101,1\n");
    REQUIRE(standard.axis == Present && standard.frames[1].t == 4 && !(standard.frames[1].flags & Gap));
    auto qpcMs = parseCsv("TimeInSeconds,MsBetweenPresents,CPUStartQPCTimeInMs\n100,2,10008\n102,2,10011\n");
    REQUIRE(qpcMs.frames[1].t == 4 && !(qpcMs.frames[1].flags & Gap));
    auto ticks = parseCsv("TimeInQPC,MsBetweenPresents,CPUStartQPC\n"
                          "9007199254740993,1,1000\n9007199254741094,1,2000\n", 100000);
    REQUIRE(abs(ticks.frames[1].t - 2.01) < 1e-10);
    auto noPresentTime = parseCsv("CPUStartQPC,MsBetweenPresents\n1000,2\n1200,2\n", 10000);
    REQUIRE(noPresentTime.frames[1].t == 4 && !(noPresentTime.frames[1].flags & Gap));
    auto missingTime = parseCsv("TimeInMs,MsBetweenPresents\n100,2\nNA,4\n106,2\n");
    REQUIRE(missingTime.frames[2].t == 8 && !(missingTime.frames[2].flags & Gap));
    // v2 FrameTime starts at the CPU timestamp, so the frame ends one duration later.
    auto v2 = parseCsv("CPUStartQPC,FrameTime\n100000,2\n100030,4\n", 10000);
    REQUIRE(v2.axis == CPU && v2.frames[0].t == 2 && v2.frames[1].t == 7);
    auto v2Ms = parseCsv("CPUStartQPCTime,FrameTime\n10000,2\n10003,4\n", 10000);
    REQUIRE(v2Ms.frames[1].t == 7);
    auto chains = parseCsv("ProcessID,SwapChainAddress,MsBetweenPresents\n"
                           "1,A,2\n1,A,NA\n1,B,3\n1,A,2\n1,B\n2,B,2\n1,B,3\n");
    REQUIRE(chains.invalid == 2 && chains.frames.size() == 5);
    REQUIRE(!(chains.frames[1].flags & Gap) && (chains.frames[2].flags & Gap) && chains.frames[2].t == 4);
    REQUIRE(!(chains.frames[3].flags & Gap) && (chains.frames[4].flags & Gap) && chains.frames[4].t == 6);
    for (string s : vector<string>{"", "{}", js.str() + "X", js.str().substr(0, 80), string(120000, '[')})
        REQUIRE(fails([&] {
            stringstream bad(s);
            readJson(bad);
        }));
    for (string s : vector<string>{"x,y\n1,2", "FrameTime\nNaN", "FrameTime\n1e100", "FrameTime\n\"123",
                                   "FrameTime\n" + string(70000, '1')})
        REQUIRE(fails([&] {
            stringstream bad(s);
            readCsv(bad);
        }));
    auto path = fs::temp_directory_path() /
                (fs::path(u8"замер-") += to_string(chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    save(path, r, z);
    REQUIRE(analyze(load(path)).s.n == 1000);
    fs::remove(path);
    Condition a{"Mirage", "1", "1080", "400", "500", "setting", "0"}, b = a;
    b.value = "1";
    vector<shared_ptr<Run>> va(3, make_shared<Run>(synth(4, 3000))), vb(3, make_shared<Run>(synth(3, 4000)));
    REQUIRE(compare(va, vb, a, b, 200, 5000).issue == CompareIssue::Duplicate);
    va[1] = make_shared<Run>(synth(4.01, 3000));
    va[2] = make_shared<Run>(synth(4.02, 3000));
    vb[1] = make_shared<Run>(synth(3.01, 4000));
    vb[2] = make_shared<Run>(synth(3.02, 4000));
    REQUIRE(compare(va, vb, a, b, 200, 5000).verdict == 1);
    REQUIRE(compare(vb, va, b, a, 200, 5000).verdict == 2);
    REQUIRE(compare(va, vb, a, b, 0, 50000).issue == CompareIssue::Duration);
    REQUIRE(compare({va[0]}, vb, a, b, 0, 5000).issue == CompareIssue::Repeats);
    REQUIRE(delta({10, 0, 0, 9, 0, 0}) == "-10.0%");
    REQUIRE(delta({0, 0, 0, 1, 0, 0}) == "—");
    vb[2]->lost = 1;
    REQUIRE(compare(va, vb, a, b, 0, 5000).issue == CompareIssue::Loss);
    vb[2]->lost = 0;
    vb[2]->cfg.factor = 4.;
    REQUIRE(compare(va, vb, a, b, 0, 5000).issue == CompareIssue::Detector);
    vb[2]->cfg.factor = 2.5;
    REQUIRE(compare(va, va, a, b, 0, 5000).verdict == 0);
    b.map = "other";
    REQUIRE(compare(va, vb, a, b, 0, 5000).verdict == -1);
    auto primary = synth(2, 2000);
    for (auto &f : primary.frames)
        f.thread = 1;
    auto other = primary;
    for (auto &f : other.frames)
        f.stream = 2;
    primary.frames.insert(primary.frames.end(), other.frames.begin(), other.frames.begin() + 1900);
    auto pr = analyze(primary);
    REQUIRE(pr.s.n == 2000 && pr.s.secondary == 1900);
    Run focus = synth(2, 1000, 512);
    focus.frames[499].flags = Hidden;
    REQUIRE(analyze(focus).peaks.empty());
    auto overlap = demo();
    for (auto &s : overlap.signals)
        if (s.kind == Ready)
            s.thread = 2;
    REQUIRE(evidence(overlap, analyze(overlap), 0).lead == -1);
    auto noisy = demo();
    for (int j = 1; j < 1200; ++j)
        noisy.signals.push_back({double(j * 10), 10.f, Ready, 1});
    auto ne = evidence(noisy, analyze(noisy), 0);
    REQUIRE(ne.lead == -1 && ne.control[Ready] > 0);
    stringstream boolCSV("MsBetweenPresents,Focused,Dropped\n2,False,true\n3,true,false\n");
    REQUIRE(analyze(readCsv(boolCSV)).s.n == 1);
    mt19937 g(123);
    for (int j = 0; j < 300; j++) {
        auto m = synth(2, 60 + j % 2);
        vector<double> vals;
        double now = 0;
        for (auto &f : m.frames) {
            f.ms = 2 + int(g() % 91) / 100.;
            f.t = now += f.ms;
            vals.push_back(f.ms);
        }
        double mid = med(vals);
        for (auto &k : vals)
            k = abs(k - mid);
        m.cfg.factor = 1.1;
        m.cfg.margin = 0;
        double x = mid + 6 * med(vals) + (j % 3 == 0 ? .001 : -.001);
        m.frames.push_back({now + x, x});
        REQUIRE((analyze(m).peaks.size() > 0) == (x > max(mid * 1.1, mid + 6 * med(vals))));
    }
    cout << "PASS " << checks << " assertions\n";
}
