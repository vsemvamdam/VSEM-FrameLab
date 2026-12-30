#include "lab.hpp"
#include <charconv>
#include <cstdlib>
#include <cctype>
#include <optional>
namespace lab {
namespace {
[[noreturn]] void bad() { throw runtime_error("Invalid format, value or size / Неверный формат, значение или размер"); }
void bom(istream &s) {
    if (s.peek() == 239) {
        s.get();
        if (s.get() != 187 || s.get() != 191)
            bad();
    }
}
string clean(string x) {
    auto start = x.find_first_not_of(" \r\t");
    if (start == string::npos)
        return {};
    x = x.substr(start, x.find_last_not_of(" \r\t") - start + 1);
    for (char &c : x)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return x;
}
vector<string> split(const string &line, char sep) {
    vector<string> cols;
    string w;
    bool quoted = false, after = false;
    for (size_t i = 0; i < line.size(); i++) {
        char c = line[i];
        if (!c)
            bad();
        if (quoted) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    w += '"';
                    i++;
                } else {
                    quoted = false;
                    after = true;
                }
            } else
                w += c;
        } else if (c == sep) {
            cols.push_back(clean(w));
            w.clear();
            after = false;
        } else if (c == '"' && w.empty() && !after)
            quoted = true;
        else if (c == '"' || (after && !isspace((unsigned char)c)))
            bad();
        else
            w += c;
        if (cols.size() > 192 || w.size() > 4096)
            bad();
    }
    if (quoted)
        bad();
    cols.push_back(clean(w));
    return cols;
}
double number(string x, double fallback = -1) {
    if (x.empty() || x == "na" || x == "n/a" || x == "-")
        return fallback;
    replace(x.begin(), x.end(), ',', '.');
    if (x.size() > 42 || x.find_first_not_of("0123456789.e+-") != string::npos)
        bad();
    char *end = nullptr;
    double n = strtod(x.c_str(), &end);
    if (*end || !isfinite(n) || abs(n) > 1e18)
        bad();
    return n;
}
optional<uint64_t> qpcTick(const string &text) {
    uint64_t tick;
    auto result = from_chars(text.data(), text.data() + text.size(), tick);
    if (result.ec == errc{} && result.ptr == text.data() + text.size())
        return tick;
    // Handle missing values and integral ticks written in decimal/scientific notation.
    double value = number(text);
    if (value < 0)
        return nullopt;
    if (value != trunc(value))
        bad();
    return uint64_t(value);
}
unsigned natural(double n, double limit = 4294967295.) {
    if (n < 0 || n > limit || trunc(n) != n)
        bad();
    return unsigned(n);
}
struct Reader {
    istream &in;
    void expect(string_view text) {
        in >> ws;
        for (char c : text)
            if (in.get() != c)
                bad();
    }
    double get() {
        in >> ws;
        string token;
        auto digit = [&] { return in.peek() >= '0' && in.peek() <= '9'; };
        auto take = [&] {
            if (token.size() >= 40)
                bad();
            token += char(in.get());
        };
        auto digits = [&] {
            if (!digit())
                bad();
            while (digit())
                take();
        };
        if (in.peek() == '-')
            take();
        if (in.peek() == '0')
            take();
        else
            digits();
        if (in.peek() == '.') {
            take();
            digits();
        }
        if (in.peek() == 'E' || in.peek() == 'e') {
            take();
            if (in.peek() == '-' || in.peek() == '+')
                take();
            digits();
        }
        return number(token);
    }
    double next() {
        expect(",");
        return get();
    }
    unsigned u(double limit = 4294967295.) { return natural(next(), limit); }
    template <class F> void rows(size_t limit, F fn) {
        in >> ws;
        if (in.peek() != ']')
            for (size_t i = 0;; i++) {
                if (i >= limit)
                    bad();
                if (i)
                    expect(",");
                expect("[");
                fn();
                expect("]");
                in >> ws;
                if (in.peek() == ']')
                    break;
            }
        expect("]");
    }
};
} // namespace
void validate(const Run &r) {
    auto c = r.cfg;
    if (r.frames.empty() || r.frames.size() > MaxFrames || r.signals.size() > MaxSignals || r.axis < 0 ||
        r.axis > Display || r.coverage >= 1u << Kinds ||
        !(c.window >= 250 && c.window <= 10000 && c.minimum >= 10 && c.minimum <= 5000 && c.factor >= 1.1 &&
          c.factor <= 10 && c.deviations >= 0 && c.deviations <= 30 && c.margin >= 0 && c.margin <= 100))
        bad();
    for (auto &f : r.frames)
        if (!(f.t >= 0 && f.t < MaxTime && f.ms >= 0 && f.ms <= MaxTime && f.shown >= -1 && f.shown <= MaxTime &&
              f.gpu >= -1 && f.gpu <= MaxTime && f.queue >= -1 && f.queue <= MaxTime && f.flags <= 255 &&
              f.stream > 0 && f.stream <= 4096 && f.thread <= 65535 && f.mode <= 4096))
            bad();
    for (auto &e : r.signals)
        if (!(e.t >= 0 && e.t < MaxTime && e.ms >= 0 && e.ms <= 60000 && e.kind >= 0 && e.kind < Kinds &&
              e.thread <= 65535 && e.module <= 65535))
            bad();
}
Run readCsv(istream &in, double hz, unsigned pid) {
    bom(in);
    string line;
    Run r;
    size_t bytes = 0;
    auto lineRead = [&]() {
        line.clear();
        while (true) {
            int c = in.get();
            if (c == EOF)
                return !line.empty();
            if (++bytes > MaxBytes || line.size() > 65536)
                bad();
            if (c == '\n')
                return true;
            line += char(c);
        }
    };
    if (!lineRead())
        bad();
    char delim = count(line.begin(), line.end(), ';') > count(line.begin(), line.end(), ',') ? ';' : ',';
    auto cols = split(line, delim);
    map<string, int> h;
    for (size_t i = 0; i < cols.size(); i++) {
        if (!cols[i].empty() && !h.emplace(cols[i], int(i)).second)
            bad();
    }
    auto col = [&](initializer_list<string> names) {
        for (auto &n : names)
            if (h.count(n))
                return h[n];
        return -1;
    };
    int dt = col({"msbetweenpresents", "presentms", "frametime", "msbetweenappstart", "frametime (ms)", "frametimeus",
                  "frametime (us)", "frametimes", "msbetweendisplaychange", "displayedtime"});
    if (dt < 0)
        bad();
    string metric = cols[dt];
    bool own = metric == "presentms";
    if (metric == "msbetweendisplaychange" || metric == "displayedtime")
        r.axis = Display;
    else if (!own && metric != "msbetweenpresents")
        r.axis = CPU;
    double unit = metric == "frametimes" ? 1000 : metric == "frametimeus" || metric == "frametime (us)" ? .001 : 1;
    // PresentStartTime ends a Present interval. CPUStart is a different clock point.
    int stamp = col({"endms"});
    int presentStamp = col({"timeinms", "timeinseconds", "timeinqpc", "qpctime"});
    int cpuStamp = col({"cpustarttimeinseconds", "cpustarttime", "cpustartqpctime", "cpustarttimeinms",
                        "cpustartqpctimeinms", "cpustartqpc"});
    if (stamp < 0) {
        stamp = r.axis == CPU && cpuStamp >= 0 ? cpuStamp : presentStamp;
        if (stamp < 0 && r.axis == Display)
            stamp = cpuStamp;
    }
    const string clockName = stamp < 0 ? "" : cols[stamp];
    // PresentMon 2.3.1 default metrics with --qpc_time_ms label relative milliseconds TimeInSeconds.
    bool mislabeledMs = clockName == "timeinseconds" && h.count("cpustartqpctimeinms");
    bool rawQpc = clockName == "timeinqpc" || clockName == "cpustartqpc";
    bool legacyQpc = clockName == "qpctime";
    bool hasHz = hz >= 1000 && hz <= 1e10;
    bool seconds = (clockName == "timeinseconds" && !mislabeledMs) || clockName == "cpustarttimeinseconds" || legacyQpc;
    int process = col({"processid"}), chain = col({"swapchainaddress", "stream"}), app = col({"application"}),
        thread = col({"threadid", "thread"}), mode = col({"presentmode", "mode"}), type = col({"frametype"}),
        drop = col({"dropped"}), disp = col({"msbetweendisplaychange", "displayedtime", "displayms"}),
        gpu = col({"msgpubusy", "gpubusy", "msgpuactive", "gpums"}), q = col({"queuems", "msuntilrenderstart"}),
        lost = col({"lost", "eventslost"}), focus = col({"focused"}), flag = col({"flags"}), axis = col({"axis"}),
        demoCol = col({"demo"}), labLost = col({"lablost"}), labInvalid = col({"labinvalid"}),
        window = col({"windowms"}), minimum = col({"minsamples"}), factorCol = col({"factor"}),
        deviations = col({"deviations"}), margin = col({"marginms"});
    bool metadata = own && (labLost >= 0 || labInvalid >= 0);
    if (metadata && min({labLost, labInvalid, window, minimum, factorCol, deviations, margin, flag, axis, demoCol}) < 0)
        bad();
    unsigned reportedLost = 0, reportedInvalid = 0;
    if (pid && process < 0)
        bad();
    map<string, unsigned> streams, threads, modes;
    struct StreamState {
        double end = -1;
        bool missing = false;
    };
    map<unsigned, StreamState> states;
    auto alias = [](map<string, unsigned> &m, const string &x, unsigned limit) {
        if (x.empty())
            return 0u;
        auto v = m.emplace(x, unsigned(m.size() + 1)).first->second;
        if (v > limit)
            bad();
        return v;
    };
    optional<double> origin;
    uint64_t firstTick = 0;
    while (lineRead()) {
        if (line.empty() || line == "\r")
            continue;
        auto row = split(line, delim);
        bool malformed = row.size() != cols.size();
        if (malformed && int(row.size()) <= max({process, app, chain})) {
            // Without the stream identity, only the file-wide invalid count is reliable.
            ++r.invalid;
            continue;
        }
        auto value = [&](int i) { return i < 0 ? string{} : row[i]; };
        auto n = [&](int i, double def = -1.) { return number(value(i), def); };
        auto name = value(app);
        if (name == "vsem-framelab.exe" || name == "framelab-cli.exe" || name == "framelab-collector.exe")
            continue;
        if (pid && (malformed ? value(process) != to_string(pid) : natural(n(process)) != pid))
            continue;
        Frame f;
        f.stream = alias(streams, value(process) + "|" + name + "|" + value(chain), 4096);
        auto &state = states[f.stream];
        f.ms = malformed ? 0 : n(dt) * unit;
        if (f.ms <= 0) {
            ++r.invalid;
            state.missing = true;
            continue;
        }
        f.thread = alias(threads, value(thread), 65535);
        f.mode = alias(modes, value(mode), 4096);
        if (f.ms > MaxTime)
            bad();
        if (state.missing) {
            f.flags |= Gap;
            state.missing = false;
        }
        auto ty = value(type);
        if (ty == "repeated")
            f.flags |= Repeat;
        else if (ty.find("xess") != string::npos || ty.find("afmf") != string::npos ||
                 ty.find("generated") != string::npos || ty.find("dlss") != string::npos)
            f.flags |= Generated;
        else if (ty != "application")
            f.flags |= Unknown;
        if (value(drop) == "true" || (value(drop) != "false" && n(drop, 0) > 0) ||
            (disp >= 0 && cols[disp] == "displayedtime" && n(disp) < 0))
            f.flags |= Dropped;
        if (value(focus) == "false" || (value(focus) != "true" && n(focus, 1) == 0))
            f.flags |= Hidden;
        if (n(lost, 0) > 0) {
            f.flags |= Gap;
            r.lost = unsigned(min(4294967295., double(r.lost) + natural(n(lost), 1000000)));
        }
        if (own && flag >= 0) {
            f.flags = (f.flags & Gap) | natural(n(flag), 255);
            if (axis >= 0) {
                auto current = int(natural(n(axis), 2));
                if (!r.frames.empty() && r.axis != current)
                    bad();
                r.axis = current;
            }
            bool isDemo = natural(n(demoCol, 0), 1) != 0;
            if (!r.frames.empty() && r.demo != isDemo)
                bad();
            r.demo = isDemo;
            if (metadata) {
                unsigned loss = natural(n(labLost)), invalid = natural(n(labInvalid));
                Config cfg{n(window), n(factorCol), n(deviations), n(margin), natural(n(minimum))};
                if (!r.frames.empty() && (reportedLost != loss || reportedInvalid != invalid || !(r.cfg == cfg)))
                    bad();
                r.cfg = cfg;
                reportedLost = loss;
                reportedInvalid = invalid;
                r.hasDetector = true;
            }
        }
        f.gpu = float(n(gpu));
        f.shown = float(n(disp));
        f.queue = float(max(-1., n(q)));
        if (f.gpu >= 0)
            r.coverage |= 1 << Gpu;
        if (f.queue >= 0)
            r.coverage |= 1 << Queue;
        f.t = max(0., state.end) + f.ms;
        // v1 emits QPCTime as integer ticks or, with --qpc_time_ms, decimal seconds.
        // Full v1 files use the unambiguous TimeInSeconds column above.
        bool ticks = rawQpc || (legacyQpc && row[stamp].find_first_of(".,") == string::npos);
        bool wallClock = clockName == "timeinseconds" && row[stamp].find(':') != string::npos;
        optional<double> ts;
        if (ticks && hasHz) {
            if (auto tick = qpcTick(row[stamp])) {
                // Subtract before conversion to preserve tick differences above 2^53.
                if (!origin)
                    firstTick = *tick;
                ts = (*tick >= firstTick ? double(*tick - firstTick) : -double(firstTick - *tick)) * 1000 / hz;
            }
        } else if (!ticks && !wallClock && stamp >= 0) {
            double value = n(stamp);
            if (value >= 0)
                ts = value * (seconds ? 1000 : 1);
        }
        if (ts) {
            if (stamp == cpuStamp && r.axis == CPU)
                *ts += f.ms;
            if (!origin)
                origin = ticks ? *ts - f.t : own ? 0 : max(0., *ts - f.t);
            f.t = max(0., *ts - *origin);
            if (state.end >= 0 && f.t <= state.end)
                f.flags |= Reset;
            if (state.end >= 0 && r.axis == Present && f.t - state.end > f.ms + max(2., f.ms * .25) && !own)
                f.flags |= Gap;
        }
        state.end = f.t;
        if (r.frames.size() >= MaxFrames)
            bad();
        r.frames.push_back(f);
    }
    if (in.bad())
        bad();
    auto add = [](unsigned a, unsigned b) { return unsigned(min(4294967295ULL, (unsigned long long)a + b)); };
    r.lost = add(r.lost, reportedLost);
    r.invalid = add(r.invalid, reportedInvalid);
    validate(r);
    return r;
}
void writeCsv(ostream &o, const Run &r, const Result &z) {
    validate(r);
    o << "EndMs,PresentMs,DisplayMs,GpuMs,QueueMs,Flags,Stream,Thread,Mode,Axis,Demo,Peak,"
         "LabLost,LabInvalid,WindowMs,MinSamples,Factor,Deviations,MarginMs\r\n" << setprecision(17);
    ostringstream meta;
    meta << setprecision(17) << ',' << r.lost << ',' << r.invalid << ',' << r.cfg.window << ',' << r.cfg.minimum
         << ',' << r.cfg.factor << ',' << r.cfg.deviations << ',' << r.cfg.margin << "\r\n";
    auto suffix = meta.str();
    vector<bool> peak(r.frames.size());
    for (auto &e : z.peaks)
        peak[e.peak] = true;
    size_t i = 0;
    for (auto &f : r.frames)
        o << f.t << ',' << f.ms << ',' << f.shown << ',' << f.gpu << ',' << f.queue << ',' << f.flags << ',' << f.stream
          << ',' << f.thread << ',' << f.mode << ',' << r.axis << ',' << r.demo << ',' << peak[i++] << suffix;
}
void writeJson(ostream &o, const Run &r, const Result &z) {
    validate(r);
    auto c = r.cfg;
    auto s = z.s;
    o << setprecision(17) << "{\"FrameLab\":1,\"meta\":[" << r.demo << ',' << r.axis << ',' << r.lost << ','
      << r.invalid << ',' << r.coverage << "],\"detector\":[" << c.window << ',' << c.minimum << ',' << c.factor << ','
      << c.deviations << ',' << c.margin << "],\"frames\":[";
    bool comma = false;
    for (auto &f : r.frames) {
        if (comma)
            o << ',';
        comma = true;
        o << "\n[" << f.t << ',' << f.ms << ',' << f.shown << ',' << f.gpu << ',' << f.queue << ',' << f.flags << ','
          << f.stream << ',' << f.thread << ',' << f.mode << ']';
    }
    o << "],\"signals\":[";
    comma = false;
    for (auto &e : r.signals) {
        if (comma)
            o << ',';
        comma = true;
        o << "\n[" << e.t << ',' << e.ms << ',' << e.kind << ',' << e.thread << ',' << e.module << ']';
    }
    o << "],\"summary\":[" << s.n << ',' << s.duration << ',' << s.avg << ',' << s.med << ',' << s.p95 << ',' << s.p99
      << ',' << s.p999 << ',' << s.low << ',' << s.low01 << ',' << s.worst << ',' << s.rate << ',' << s.excess
      << "],\"episodes\":[";
    comma = false;
    for (auto &e : z.peaks) {
        if (comma)
            o << ',';
        comma = true;
        o << '[' << e.begin << ',' << e.peak << ',' << e.end << ',' << e.baseline << ',' << e.extra << ']';
    }
    o << "]}\n";
}
Run readJson(istream &in) {
    bom(in);
    Reader p{in};
    Run r;
    p.expect("{\"FrameLab\":1,\"meta\":[");
    r.hasDetector = true;
    r.demo = natural(p.get(), 1);
    r.axis = p.u(2);
    r.lost = p.u();
    r.invalid = p.u();
    r.coverage = p.u();
    p.expect("],\"detector\":[");
    auto &c = r.cfg;
    c.window = p.get();
    c.minimum = p.u();
    c.factor = p.next();
    c.deviations = p.next();
    c.margin = p.next();
    p.expect("],\"frames\":[");
    p.rows(MaxFrames, [&] {
        Frame f;
        f.t = p.get();
        f.ms = p.next();
        f.shown = float(p.next());
        f.gpu = float(p.next());
        f.queue = float(p.next());
        f.flags = p.u();
        f.stream = p.u();
        f.thread = p.u();
        f.mode = p.u();
        r.frames.push_back(f);
    });
    p.expect(",\"signals\":[");
    p.rows(MaxSignals, [&] {
        Signal e;
        e.t = p.get();
        e.ms = float(p.next());
        e.kind = p.u(Kinds - 1);
        e.thread = p.u();
        e.module = p.u();
        r.signals.push_back(e);
    });
    p.expect(",\"summary\":[");
    p.get();
    for (int i = 1; i < 12; i++)
        p.next();
    p.expect("],\"episodes\":[");
    p.rows(MaxFrames, [&] {
        p.get();
        for (int i = 1; i < 5; i++)
            p.next();
    });
    p.expect("}");
    in >> ws;
    if (!in.eof())
        bad();
    validate(r);
    return r;
}
Run load(const fs::path &path, double hz, unsigned pid) {
    if (!fs::is_regular_file(path) || fs::file_size(path) > MaxBytes)
        bad();
    ifstream in(path, ios::binary);
    if (!in)
        bad();
    return clean(path.extension().string()) == ".json" ? readJson(in) : readCsv(in, hz, pid);
}
void save(const fs::path &path, const Run &r, const Result &z) {
    ofstream out(path, ios::binary);
    out.exceptions(ios::failbit | ios::badbit);
    if (clean(path.extension().string()) == ".csv")
        writeCsv(out, r, z);
    else
        writeJson(out, r, z);
    out.close();
}
Run demo() {
    Run r;
    r.demo = true;
    double t = 0;
    for (int i = 0; i < 4200; i++) {
        double d = 2.8 + .09 * sin(i * .72) + .045 * sin(i * .27);
        if (i == 850 || i == 2100 || i == 3350)
            d = i == 2100 ? 32 : i == 850 ? 18 : 25;
        t += d;
        Frame f{t, d, float(d), 1.7f, .32f, 0, 1, 1, 1};
        if (d > 10) {
            r.signals.push_back({t - 1, float(d - 4), Ready, 1});
            if (i == 2100)
                r.signals.push_back({t + 156, 0, Mark});
        }
        if (i == 3370)
            r.signals.push_back({t, 0, Audio});
        r.frames.push_back(f);
    }
    r.coverage = (1 << Ready) | (1 << Gpu) | (1 << Queue) | (1 << Audio) | (1 << Mark);
    return r;
}
} // namespace lab
