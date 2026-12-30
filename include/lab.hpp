#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
namespace lab {
using namespace std;
namespace fs = std::filesystem;
constexpr size_t MaxFrames = 1250000, MaxSignals = 100000, MaxBytes = 256 * 1024 * 1024;
constexpr double MaxTime = 86400000.;
enum Flag : unsigned {
    Gap = 1,
    Hidden = 2,
    Dropped = 4,
    Generated = 8,
    Exclude = 16,
    Unknown = 32,
    Reset = 64,
    Repeat = 128
};
// A discarded frame still has a real Present start. Only the display axis
// needs proof of a display change. Keep CPU-import semantics unchanged.
constexpr unsigned Skip = Gap | Hidden | Generated | Exclude | Repeat;
enum Kind { Ready, Gpu, Queue, Disk, Fault, Dpc, Isr, L3, Evict, Dwm, Audio, Mark, Load, Kinds };
struct Frame {
    double t = 0, ms = 0;                   // relative end time in ms, duration
    float shown = -1, gpu = -1, queue = -1; // display delta, GPU active, Present -> GPU start
    unsigned flags = 0, stream = 1, thread = 0, mode = 0;
};
inline constexpr array<const char *, 12> DriverNames = {"ntoskrnl.exe", "dxgkrnl.sys",  "nvlddmkm.sys", "amdkmdag.sys",
                                                        "ndis.sys",     "storport.sys", "stornvme.sys", "wdf01000.sys",
                                                        "usbxhci.sys",  "tcpip.sys",    "portcls.sys",  "hdaudbus.sys"};
struct Signal {
    double t = 0;
    float ms = 0;
    int kind = 0;
    unsigned thread = 0, module = 0; // ephemeral aliases, 0 = global
};
enum Axis { Present, CPU, Display };
struct Config {
    double window = 2000, factor = 2.5, deviations = 6, margin = 3;
    unsigned minimum = 60;
    bool operator==(const Config &) const = default;
};
struct Run {
    vector<Frame> frames;
    vector<Signal> signals;
    unsigned lost = 0, invalid = 0, coverage = 0;
    bool demo = false, hasDetector = false;
    int axis = Present;
    Config cfg;
};
struct Episode {
    size_t begin = 0, peak = 0, end = 0;
    double baseline = 0, extra = 0;
    bool hang = false, repeating = false;
};
struct Stats {
    size_t n = 0, ignored = 0, unknown = 0, discard = 0, generated = 0, secondary = 0;
    double duration = 0, avg = 0, med = 0, p95 = 0, p99 = 0, p999 = 0, low = 0, low01 = 0, worst = 0, rate = 0,
           excess = 0;
};
struct Result {
    Stats s;
    vector<Episode> peaks;
    vector<unsigned> segment;
    vector<size_t> valid;
    vector<double> baseline;
};
struct Evidence {
    array<double, Kinds> value{};
    array<unsigned, Kinds> count{}, control{};
    array<unsigned, Kinds> modules{};
    unsigned controls = 0, episodes = 0;
    int lead = -1;
    double offset = 0;
};
struct Condition {
    string map, section, resolution, limit, driver, setting, value;
    bool matches(const Condition &) const;
};
struct Metric {
    double a, amin, amax, b, bmin, bmax;
};
enum class CompareIssue { None, Labels, Source, Loss, Detector, Duration, Coverage, Duplicate, Repeats, Scatter };
struct Comparison {
    CompareIssue issue = CompareIssue::None;
    vector<Metric> metrics;
    int verdict = 0;
    double window = 0;
}; // -1 mismatch, 0 uncertain, 1 B better, 2 A better
string num(double x, int digits = 2);
string label(int k, bool en = false);
string advice(int k, bool en = false);
string verdict(int code, bool en = false);
string reason(CompareIssue issue, bool en = false);
string delta(const Metric &);
string card(const Run &, const Result &, size_t index, bool en = false);
string summary(const Run &, const Result &, bool en = false);
Result analyze(const Run &, double from = 0, double to = MaxTime, bool displayed = false);
Evidence evidence(const Run &, const Result &, size_t index);
Comparison compare(const vector<shared_ptr<Run>> &, const vector<shared_ptr<Run>> &, const Condition &,
                   const Condition &, double warmup, double length);
Run readCsv(istream &, double qpcHz = 0, unsigned pid = 0);
Run readJson(istream &);
Run load(const fs::path &, double hz = 0, unsigned pid = 0);
void writeJson(ostream &, const Run &, const Result &);
void writeCsv(ostream &, const Run &, const Result &);
void save(const fs::path &, const Run &, const Result &);
Run demo();
void validate(const Run &);
inline double med(vector<double> v) {
    if (v.empty())
        return 0;
    sort(v.begin(), v.end());
    return (v[(v.size() - 1) / 2] + v[v.size() / 2]) / 2;
}
inline bool incomplete(const Run &r) {
    return r.lost || r.invalid || any_of(r.frames.begin(), r.frames.end(), [](auto &f) { return f.flags & Gap; });
}
inline unsigned skipMask(const Run &r, bool displayed = false) {
    return Skip | ((displayed || r.axis != Present) ? unsigned(Dropped) : 0u);
}
inline unsigned mainStream(const Run &r) {
    map<unsigned, size_t> counts;
    size_t best = 0;
    unsigned which = 0;
    for (auto &f : r.frames)
        if (!(f.flags & skipMask(r)) && ++counts[f.stream] > best) {
            best = counts[f.stream];
            which = f.stream;
        }
    return which;
}
} // namespace lab
