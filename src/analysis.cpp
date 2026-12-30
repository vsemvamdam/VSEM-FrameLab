#include "lab.hpp"
namespace lab {
string num(double x, int d) {
    ostringstream s;
    s << fixed << setprecision(d) << x;
    return s.str();
}
namespace {
// Sorted rolling window. kth absolute deviation is an order statistic of two
// monotone sequences extending out from the median, no per-frame MAD sort.
struct History {
    deque<pair<double, double>> q;
    vector<double> v;
    void clear() {
        q.clear();
        v.clear();
    }
    void trim(double t) {
        while (!q.empty() && (q.front().first < t || q.size() >= 16384)) {
            v.erase(lower_bound(v.begin(), v.end(), q.front().second));
            q.pop_front();
        }
    }
    void add(double t, double x) {
        q.emplace_back(t, x);
        v.insert(upper_bound(v.begin(), v.end(), x), x);
    }
    double median() const { return (v[(v.size() - 1) / 2] + v[v.size() / 2]) / 2; }
    double deviation(double m) const {
        int n = int(v.size()), p = n / 2;
        auto a = [&](int i) { return i < 0 ? -1. : i >= p ? MaxTime : m - v[p - 1 - i]; };
        auto b = [&](int i) { return i < 0 ? -1. : i >= n - p ? MaxTime : v[p + i] - m; };
        int lo = 0, hi = p;
        while (lo <= hi) {
            int i = (lo + hi) / 2, j = p - i;
            if (a(i - 1) > b(j))
                hi = i - 1;
            else if (b(j - 1) > a(i))
                lo = i + 1;
            else {
                double right = min(a(i), b(j));
                return (n % 2) ? right : (right + max(a(i - 1), b(j - 1))) * .5;
            }
        }
        return 0;
    }
};
bool newLimit(const Run &r, size_t i, double prev) {
    auto &f = r.frames[i];
    if (f.ms >= 100 || (f.ms > prev * .69 && f.ms < prev * 1.42))
        return false;
    int n = 0, near = 0;
    for (size_t j = i; j < r.frames.size() && j < i + 80 && n < 18; ++j) {
        auto &u = r.frames[j];
        if (u.stream != f.stream)
            continue;
        if ((u.flags & (skipMask(r) | Reset)) || u.mode != f.mode)
            break;
        ++n;
        if (abs(u.ms - f.ms) < max(.12, f.ms * .09))
            ++near;
    }
    return n == 18 && near >= 16;
}
} // namespace
Result analyze(const Run &r, double from, double to, bool displayed) {
    Result out;
    auto &s = out.s;
    auto &peaks = out.peaks;
    auto &c = r.cfg;
    auto main = mainStream(r);
    History h;
    unsigned seg = 0, mode = 0;
    double last = -1;
    vector<double> times;
    out.segment.resize(r.frames.size());
    out.baseline.resize(r.frames.size());
    auto reset = [&]() {
        h.clear();
        ++seg;
    };
    for (size_t i = 0; i < r.frames.size(); ++i) {
        auto &f = r.frames[i];
        if (f.stream != main) {
            ++s.secondary;
            continue;
        }
        double x = displayed ? f.shown : f.ms;
        if (f.t < from || f.t > to)
            continue;
        if (f.flags & Dropped)
            ++s.discard;
        if (f.flags & (Generated | Repeat))
            ++s.generated;
        if ((f.flags & (Gap | Exclude | Hidden | Reset)) || f.t <= last || mode != f.mode ||
            f.t - last > max(2500., x + 100.))
            reset();
        mode = f.mode;
        last = f.t;
        if ((f.flags & skipMask(r, displayed)) || x <= 0 || x > 5000 || !isfinite(x) || f.t - x < from - 0.001) {
            ++s.ignored;
            if (x > 5000)
                reset();
            continue;
        }
        if (f.flags & Unknown)
            ++s.unknown;
        h.trim(f.t - x - c.window);
        if (!displayed && h.v.size() >= c.minimum && newLimit(r, i, h.median()))
            reset();
        times.push_back(x);
        out.valid.push_back(i);
        out.segment[i] = seg;
        if (h.v.size() >= c.minimum) {
            double m = h.median();
            out.baseline[i] = m;
            if (x > max(c.factor * m, m + c.margin) && x > m + c.deviations * h.deviation(m)) {
                if (peaks.empty() || out.segment[peaks.back().peak] != seg ||
                    f.t - x - r.frames[peaks.back().end].t > 75.)
                    peaks.push_back({i, i, i, m});
                auto &e = peaks.back();
                if (x > (displayed ? r.frames[e.peak].shown : r.frames[e.peak].ms)) {
                    e.peak = i;
                    e.baseline = m;
                }
                e.end = i;
                e.extra += x - m;
                e.hang |= x >= 100;
                s.excess += x - m;
            }
        }
        h.add(f.t, x);
    }
    if (times.empty())
        return out;
    for (size_t i = 2; i < peaks.size(); ++i) {
        auto t = [&](size_t n) { return r.frames[peaks[n].peak].t; };
        double a = t(i) - t(i - 1), b = t(i - 1) - t(i - 2);
        if (out.segment[peaks[i].peak] == out.segment[peaks[i - 2].peak] && abs(a - b) < .15 * max(a, b))
            peaks[i].repeating = peaks[i - 1].repeating = peaks[i - 2].repeating = true;
    }
    sort(times.begin(), times.end());
    s.n = times.size();
    s.duration = accumulate(times.begin(), times.end(), 0.);
    s.avg = 1000 * s.n / s.duration;
    s.med = (times[s.n / 2] + times[(s.n - 1) / 2]) / 2;
    auto pct = [&](int q) { return times[(s.n * q + 999) / 1000 - 1]; };
    auto low = [&](int d) {
        size_t n = (s.n + d - 1) / d;
        return 1000 * n / accumulate(times.end() - n, times.end(), 0.);
    };
    s.p95 = pct(950);
    s.p99 = pct(990);
    s.p999 = pct(999);
    s.low = low(100);
    s.low01 = low(1000);
    s.worst = times.back();
    s.rate = 60000 * peaks.size() / s.duration;
    stable_sort(peaks.begin(), peaks.end(), [&](const Episode &a, const Episode &b) { return a.extra > b.extra; });
    return out;
}
bool Condition::matches(const Condition &b) const {
    for (auto field : {&map, &section, &resolution, &limit, &driver, &setting, &value, &b.driver, &b.value})
        if (field->find_first_not_of(" \t\r\n") == string::npos)
            return false;
    bool changingDriver = setting == "driver" || setting == "драйвер";
    return map == b.map && section == b.section && resolution == b.resolution && limit == b.limit &&
           setting == b.setting && value != b.value &&
           (changingDriver ? value == driver && b.value == b.driver : driver == b.driver);
}
Comparison compare(const vector<shared_ptr<Run>> &a, const vector<shared_ptr<Run>> &b, const Condition &ca,
                   const Condition &cb, double warm, double len) {
    Comparison result;
    result.verdict = -1;
    auto reject = [&](CompareIssue issue) {
        result.issue = issue;
        return result;
    };
    if (!ca.matches(cb) || a.empty() || b.empty())
        return reject(CompareIssue::Labels);
    if (!isfinite(warm) || !isfinite(len) || warm < 0 || len < 0)
        return reject(CompareIssue::Duration);
    double length = MaxTime;
    bool duplicate = false;
    vector<const Run *> seen;
    for (auto side : {&a, &b})
        for (auto &r : *side) {
            if (!r || r->frames.empty() || r->axis != a[0]->axis || r->demo != a[0]->demo)
                return reject(CompareIssue::Source);
            if (incomplete(*r))
                return reject(CompareIssue::Loss);
            // Compare timings, not names or paths. Reopening a copy is not a new trial.
            for (auto other : seen)
                if (other == r.get() ||
                    (other->frames.size() == r->frames.size() &&
                     equal(r->frames.begin(), r->frames.end(), other->frames.begin(), [](auto &f, auto &g) {
                         return abs(f.t - g.t) < 1e-6 && abs(f.ms - g.ms) < 1e-6;
                     }))) {
                    duplicate = true;
                    break;
                }
            seen.push_back(r.get());
            if (r->cfg != a[0]->cfg)
                return reject(CompareIssue::Detector);
            auto stream = mainStream(*r);
            double end = 0;
            for (auto &f : r->frames)
                if (f.stream == stream)
                    end = max(end, f.t);
            length = min(length, end - warm);
        }
    if (len > 0 && length + .001 < len)
        return reject(CompareIssue::Duration);
    if (len > 0)
        length = len;
    if (length < 1000)
        return reject(CompareIssue::Duration);
    result.window = length;
    array<array<vector<double>, 5>, 2> ms;
    for (int i = 0; i < 2; i++)
        for (auto &r : i ? b : a) {
            auto s = analyze(*r, warm, warm + length).s;
            if (s.duration < length * .9 || s.duration > length * 1.1 || s.n < 60)
                return reject(CompareIssue::Coverage);
            double values[] = {s.med, s.p99, s.low, s.rate, s.excess * 60000 / s.duration};
            for (int j = 0; j < 5; j++)
                ms[i][j].push_back(values[j]);
        }
    int w = 0, l = 0;
    for (int j = 0; j < 5; j++) {
        auto &x = ms[0][j];
        auto &y = ms[1][j];
        auto p = minmax_element(x.begin(), x.end()), q = minmax_element(y.begin(), y.end());
        Metric m{med(x), *p.first, *p.second, med(y), *q.first, *q.second};
        result.metrics.push_back(m);
        if (j >= 1 && abs(m.b - m.a) > max({m.amax - m.amin, m.bmax - m.bmin, .01 * max(m.a, m.b)})) {
            if (m.bmax < m.amin)
                (j == 2 ? l : w)++;
            if (m.amin < m.bmin)
                (j == 2 ? w : l)++;
        }
    }
    result.verdict = 0;
    if (duplicate)
        result.issue = CompareIssue::Duplicate;
    else if (a.size() < 3 || b.size() < 3)
        result.issue = CompareIssue::Repeats;
    else if (w >= 2 && !l)
        result.verdict = 1;
    else if (l >= 2 && !w)
        result.verdict = 2;
    else
        result.issue = CompareIssue::Scatter;
    return result;
}
string reason(CompareIssue issue, bool en) {
    switch (issue) {
    case CompareIssue::Labels:
        return en ? "Fill both labels and change one setting." : "Заполните условия и измените одну настройку.";
    case CompareIssue::Source:
        return en ? "Use one time axis and one data type." : "Проверьте шкалу и тип данных всех записей.";
    case CompareIssue::Loss:
        return en ? "A run has lost events or invalid rows." : "В записи есть потери событий или ошибки строк.";
    case CompareIssue::Detector:
        return en ? "Match detector settings." : "Установите одинаковые пороги детектора.";
    case CompareIssue::Duration:
        return en ? "Check warmup and window (at least 1 s)." : "Проверьте прогрев и окно (минимум 1 с).";
    case CompareIssue::Coverage:
        return en ? "Check coverage (90–110%) and frame count (60+)." : "Проверьте покрытие (90–110%) и число кадров (от 60).";
    case CompareIssue::Duplicate:
        return en ? "Identical timings. Use independent runs." : "Найдены одинаковые записи. Нужны независимые прогоны.";
    case CompareIssue::Repeats:
        return en ? "Use at least three runs per group." : "Нужно от трёх прогонов на вариант.";
    case CompareIssue::Scatter:
        return en ? "Ranges overlap or metrics disagree." : "Разброс велик или метрики расходятся.";
    default:
        return {};
    }
}
string delta(const Metric &m) {
    if (m.a == 0)
        return m.b == 0 ? "0.0%" : "—";
    double pct = 100 * (m.b / m.a - 1);
    return (pct > 0 ? "+" : "") + num(pct, 1) + "%";
}
string verdict(int v, bool en) {
    if (v < 0)
        return en ? "Conditions differ" : "Условия несопоставимы";
    if (v == 0)
        return en ? "No convincing difference" : "Убедительной разницы нет";
    return (en ? "Lower stutter in " : "Меньше рывков в ") + string(v == 1 ? "B" : "A");
}
} // namespace lab
