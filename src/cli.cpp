#include "lab.hpp"
#include <iostream>
#ifdef _WIN32
#include "win.hpp"
#endif
using namespace lab;
static int help() {
    cerr << "FrameLab-CLI self-check | analyze <CSV|JSON|demo> [out.json|out.csv] [--hz N] [--pid N]\n"
            "capture <PID|cs2> <seconds> <out.json|out.csv> [--full] [--elevate] [--print-clock]\n"
            "compare <A.json...> --b <B.json...> [--warm sec] [--length sec] [--a-label "
            "map/segment/res/fps/driver/setting/value] [--b-label ...]\n";
    return 2;
}
static bool outputPath(const fs::path &path) {
    auto ext = path.extension().string();
    for (char &c : ext)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return ext == ".json" || ext == ".csv";
}
static unsigned parsePid(const string &s) {
    if (s.empty() || s.size() > 10 || s.find_first_not_of("0123456789") != string::npos)
        throw invalid_argument("pid");
    auto id = stoull(s);
    if (!id || id > 4294967295ULL)
        throw invalid_argument("pid");
    return unsigned(id);
}
static double value(const string &s, double maxv) {
    size_t n = 0;
    double v = stod(s, &n);
    if (n != s.size() || !(v >= 0 && v <= maxv))
        throw invalid_argument("argument");
    return v;
}
static Condition parseLabel(const string &s) {
    Condition c;
    istringstream in(s);
    for (auto q : {&c.map, &c.section, &c.resolution, &c.limit, &c.driver, &c.setting, &c.value})
        if (!getline(in, *q, '/'))
            throw invalid_argument("label");
    if (!in.eof())
        throw invalid_argument("label");
    return c;
}
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetConsoleOutputCP(CP_UTF8);
    vector<string> a;
    for (int i = 0; i < argc; i++)
        a.push_back(utf(argv[i]));
#else
int main(int argc, char **argv) {
    vector<string> a(argv, argv + argc);
#endif
    try {
        if (argc < 2)
            return help();
        if (a[1] == "self-check" && argc == 2) {
            auto r = demo();
            auto z = analyze(r);
            cout << "FrameLab 1.1.4   /   PresentData 2.3.1   /   demo=" << z.peaks.size() << "\n";
#ifdef _WIN32
            for (auto &s : diagnostics(false))
                cout << s << "\n";
#else
            cout << "ETW unavailable on this platform\n";
#endif
            return z.peaks.size() != 3 ? 5 : 0;
        }
        if (a[1] == "analyze" && argc >= 3) {
            double freq = 0;
            unsigned pid = 0;
            fs::path dst;
            for (int i = 3; i < argc; i++) {
                if (a[i] == "--hz" && i + 1 < argc)
                    freq = value(a[++i], 1e10);
                else if (a[i] == "--pid" && i + 1 < argc)
                    pid = parsePid(a[++i]);
                else if (dst.empty() && !a[i].starts_with("--") && outputPath(argv[i]))
                    dst = argv[i];
                else
                    return help();
            }
            if (freq > 0 && freq < 1000)
                return help();
            auto r = a[2] == "demo" ? demo() : load(argv[2], freq, pid);
            auto z = analyze(r);
            cout << summary(r, z) << "\n";
            if (!z.peaks.empty())
                cout << card(r, z, 0) << "\n";
            if (!dst.empty()) {
                if (fs::exists(dst))
                    throw runtime_error("output exists");
                save(dst, r, z);
            }
            return z.s.n ? 0 : 4;
        }
        if (a[1] == "compare" && argc >= 5) {
            vector<shared_ptr<Run>> x, y;
            bool b = false;
            double warm = 0, len = 0;
            Condition cx, cy;
            size_t budget = 0;
            for (int i = 2; i < argc; i++) {
                if (a[i] == "--b" && !b)
                    b = true;
                else if (a[i] == "--warm" && i + 1 < argc)
                    warm = value(a[++i], 86400) * 1000;
                else if (a[i] == "--length" && i + 1 < argc)
                    len = value(a[++i], 86400) * 1000;
                else if (a[i] == "--a-label" && i + 1 < argc)
                    cx = parseLabel(a[++i]);
                else if (a[i] == "--b-label" && i + 1 < argc)
                    cy = parseLabel(a[++i]);
                else {
                    if (a[i].starts_with("--"))
                        return help();
                    auto r = make_shared<Run>(load(argv[i]));
                    budget += r->frames.size();
                    if (budget > 6000000 || x.size() + y.size() >= 40)
                        return help();
                    (b ? y : x).push_back(r);
                }
            }
            if (x.empty() || y.empty())
                return help();
            auto z = compare(x, y, cx, cy, warm, len);
            cout << verdict(z.verdict) << "\n";
            if (z.issue != CompareIssue::None)
                cout << reason(z.issue) << "\n";
            if (!z.metrics.empty())
                cout << "A × " << x.size() << "   B × " << y.size() << "   " << num(z.window / 1000) << " s\n";
            int i = 0;
            for (auto &m : z.metrics) {
                cout << array{"P50", "P99", "1% low", "episodes/min", "excess ms/min"}[i++] << "   A " << num(m.a)
                     << " [" << num(m.amin) << ", " << num(m.amax) << "]   B " << num(m.b) << " [" << num(m.bmin)
                     << ", " << num(m.bmax) << "]   Δ " << delta(m) << "\n";
            }
            return z.verdict < 0 ? 4 : 0;
        }
#ifdef _WIN32
        if (a[1] == "capture" && argc >= 5) {
            bool full = false, elevate = false, sync = false, printClock = false;
            for (int i = 5; i < argc; i++)
                if (a[i] == "--full")
                    full = true;
                else if (a[i] == "--elevate")
                    elevate = true;
                else if (a[i] == "--print-clock")
                    printClock = true;
                else if (a[i] == "--bench-sync")
                    sync = true;
                else
                    return help();
            fs::path dst = argv[4];
            if (!outputPath(dst))
                return help();
            if (fs::exists(dst))
                throw runtime_error("output exists");
            auto secs = value(a[3], 21600);
            if (secs < 1)
                return help();
            DWORD pid = 0;
            if (a[2] == "cs2") {
                for (unsigned i = 0; i < 600; i++) {
                    auto v = targets(true);
                    if (v.size() > 1) {
                        cerr << "Укажите PID\n";
                        return 2;
                    }
                    if (!v.empty()) {
                        pid = v.front().first;
                        break;
                    }
                    Sleep(500);
                }
            } else
                pid = parsePid(a[2]);
            if (!pid)
                return 4;
            if (sync) {
                bool match = false;
                for (auto &[p, name] : targets(false))
                    if (p == pid && !_wcsicmp(name.c_str(), L"FrameLab-Bench.exe"))
                        match = true;
                if (!match)
                    return 2;
            }
            cout << "Export: relative ms, numeric aliases, sensor values only" << endl;
            Capture c;
            c.begin(pid, full, elevate);
            if (sync) {
                while (!c.running && !c.done)
                    Sleep(10);
                auto event = benchReady(pid);
                if (c.done)
                    event += L".Cancel";
                Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, event.c_str()));
                if (ready.ok())
                    SetEvent(ready);
            }
            while (!c.done) {
                if (c.running && ticks() - c.start.load() >= secs * hz())
                    c.requestStop();
                Sleep(100);
            }
            if (c.error && (c.error != ERROR_BUFFER_OVERFLOW || c.run.frames.empty())) {
                cerr << errorText(c.error, false) << " (" << c.error << ")\n";
                return 3;
            }
            if (c.run.frames.empty())
                return 4;
            auto z = analyze(c.run);
            save(dst, c.run, z);
            // Explicit local correlation only. Keep absolute QPC out of exported sessions.
            if (printClock)
                cout << "capture_qpc=" << c.start.load() << " frequency=" << uint64_t(hz()) << endl;
            if (sync) {
                cout << "bench_origin=" << c.start.load() << endl;
                cout << "packet_wakes=" << c.packetWakes << " idle_timeouts=" << c.idleTimeouts << endl;
            }
            cout << summary(c.run, z) << "\ncpu_pct=" << num(c.cpu, 4) << " peak_mb=" << num(c.peakMB)
                 << " lost=" << c.lost << " kernel=" << c.kernel << " coverage=" << c.coverage
                 << " startup=" << c.startup << endl;
            if (c.error) {
                cerr << "Capture limit reached. Partial capture saved.\n";
                return 3;
            }
            return z.s.n ? 0 : 4;
        }
#endif
        return help();
    } catch (const out_of_range &) {
        return help();
    } catch (const invalid_argument &) {
        return help();
    } catch (const exception &) {
        cerr << "Ошибка данных или файла / invalid input or output\n";
        return 4;
    }
}
