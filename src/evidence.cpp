#include "lab.hpp"
namespace lab {
string label(int k, bool en) {
    static const char *ru[] = {
        "Готовый поток CPU", "Работа GPU",      "Present → GPU",  "Дисковый I/O", "Hard fault",  "DPC",    "ISR",
        "Переход L3",        "Вытеснение VRAM", "Композиция DWM", "Аудиосбой",    "Моя отметка", "NVML, %"};
    static const char *us[] = {
        "CPU ready wait", "GPU busy",      "Present → GPU",   "Disk I/O",     "Hard fault", "DPC",    "ISR",
        "L3 migration",   "VRAM eviction", "DWM composition", "Audio glitch", "My marker",  "NVML, %"};
    if (k < 0 || k >= Kinds)
        return en ? "Cause unknown" : "Причина не установлена";
    return en ? us[k] : ru[k];
}
string advice(int k, bool en) {
    if (k == Gpu || k == Queue)
        return en ? "Replay the same segment at lower resolution." : "Повторите тот же участок с меньшим разрешением.";
    if (k == Ready || k == L3)
        return en ? "Replay once without background recording." : "Повторите участок без фоновой записи видео.";
    if (k == Disk || k == Fault)
        return en ? "Replay the same route after loading the map." : "Повторите маршрут после прогрева карты.";
    if (k == Dpc || k == Isr)
        return en ? "Check whether the same module recurs in another trace."
                  : "Проверьте повторяемость того же модуля в новой записи.";
    if (k == Evict)
        return en ? "Test one lower texture quality level." : "Проверьте качество текстур на ступень ниже.";
    return en ? "Repeat the same demo segment with detailed tracing."
              : "Повторите участок демки с расширенной трассировкой.";
}
Evidence evidence(const Run &r, const Result &z, size_t index) {
    Evidence a;
    if (index >= z.peaks.size())
        return a;
    auto &focus = z.peaks[index];
    auto &peak = r.frames[focus.peak];
    vector<const Signal *> sig;
    for (auto &e : r.signals)
        sig.push_back(&e);
    sort(sig.begin(), sig.end(), [](auto x, auto y) { return x->t < y->t; });
    auto sample = [&](size_t i, double width, bool selected) {
        auto &f = r.frames[i];
        array<double, Kinds> v{};
        if (f.gpu >= 0)
            v[Gpu] = f.gpu;
        if (f.queue >= 0)
            v[Queue] = f.queue;
        double start = f.t - width;
        auto it = lower_bound(sig.begin(), sig.end(), start - 2000, [](auto e, double t) { return e->t < t; });
        for (; it != sig.end() && (*it)->t <= f.t + 2000; ++it) {
            auto &e = **it;
            if (e.thread && e.thread != f.thread)
                continue;
            if (e.kind == Mark) {
                if (e.t >= f.t - 500 && e.t <= f.t + 2000) {
                    v[Mark] = 1;
                    if (selected)
                        a.offset = e.t - f.t;
                }
                continue;
            }
            if (e.kind == Load) {
                if (e.t <= f.t && e.t > f.t - 1500)
                    v[Load] = e.ms;
                continue;
            }
            if (e.kind == Audio) {
                if (e.t >= start - 100 && e.t <= f.t + 100)
                    v[Audio]++;
                continue;
            }
            if (e.t < start || e.t - e.ms > f.t)
                continue;
            double x = e.ms > 0 ? max(0., min(f.t, e.t) - max(start, e.t - e.ms)) : 1;
            if (selected && (e.kind == Dpc || e.kind == Isr) && x > v[e.kind])
                a.modules[e.kind] = e.module;
            v[e.kind] = max(v[e.kind], x);
        }
        return v;
    };
    a.value = sample(focus.peak, peak.ms, true);
    auto hit = [&](auto v, int k) {
        if (k == Gpu || k == Queue || k == Ready)
            return v[k] >= max(2., focus.baseline * 1.5);
        if (k == Dpc || k == Isr)
            return v[k] >= .5;
        return v[k] > 0;
    };
    for (auto &e : z.peaks) {
        if (a.episodes == 128)
            break;
        if (abs(e.baseline - focus.baseline) > focus.baseline * .25)
            continue;
        auto v = sample(e.peak, r.frames[e.peak].ms, false);
        ++a.episodes;
        for (int k = 0; k < Kinds; k++)
            a.count[k] += hit(v, k);
    }
    double prev = -MaxTime;
    for (size_t i : z.valid) {
        if (a.controls >= 20)
            break;
        auto &f = r.frames[i];
        if (z.segment[i] != z.segment[focus.peak] || f.t - prev < max(100., peak.ms) ||
            abs(z.baseline[i] - focus.baseline) > focus.baseline * .2 ||
            abs(f.ms - focus.baseline) > focus.baseline * .25)
            continue;
        bool ok = true;
        for (size_t j = i; j > 0 && r.frames[j].t > f.t - peak.ms; --j)
            if (r.frames[j].stream == f.stream &&
                (z.segment[j] != z.segment[i] || r.frames[j].ms > focus.baseline * 1.75)) {
                ok = false;
                break;
            }
        if (!ok)
            continue;
        auto v = sample(i, peak.ms, false);
        prev = f.t;
        ++a.controls;
        for (int k = 0; k < Kinds; k++)
            a.control[k] += hit(v, k);
    }
    if (!incomplete(r))
        for (int k : {Ready, Gpu, Queue, Disk, Fault, L3, Evict, Dpc, Isr, Dwm})
            if (hit(a.value, k) && a.episodes >= 3 && a.controls >= 5 && a.count[k] * 2 > a.episodes &&
                a.count[k] * a.controls > 2 * a.control[k] * a.episodes) {
                a.lead = k;
                break;
            }
    return a;
}
string summary(const Run &r, const Result &z, bool en) {
    auto &s = z.s;
    ostringstream o;
    if (r.demo)
        o << (en ? "Demo data" : "Демонстрационные данные") << "\n";
    o << (r.axis == CPU       ? "CPU"
          : r.axis == Display ? "Display"
                              : "Present")
      << "   N " << s.n << "   " << num(s.duration / 1000) << (en ? " s" : " с") << "\nFPS " << num(s.avg, 4)
      << "    1% low " << num(s.low) << "    0.1% low " << num(s.low01) << "\nP50 " << num(s.med) << "    P95 "
      << num(s.p95) << "    P99 " << num(s.p99) << "    P99.9 " << num(s.p999) << " ms"
      << "\nMax " << num(s.worst) << " ms    " << (en ? "Episodes " : "Эпизоды ") << z.peaks.size() << "    "
      << num(s.rate) << "/min    +" << num(s.excess) << " ms"
      << "\n"
      << (en ? "Lost / invalid / secondary / excluded " : "Потери / пропуски / другие цепочки / исключено ") << r.lost
      << " / " << r.invalid << " / " << s.secondary << " / " << s.ignored << "\n"
      << (en ? "Discarded / generated or repeated / type unknown "
             : "Пропущено / генерация или повтор / тип неизвестен ")
      << s.discard << " / " << s.generated << " / " << s.unknown;
    if (s.duration < 30000 || s.n < 1000)
        o << "\n"
          << (en ? "Short run. Tail metrics may be unstable." : "Короткая запись. Оценки редких задержек нестабильны.");
    o << "\n"
      << (en ? "FPS = 1000 / mean ms. Low = 1000 / mean of slowest ceil(N × share)."
             : "FPS = 1000 / среднее мс. Low = 1000 / среднее худших ceil(N × доля).");
    return o.str();
}
string card(const Run &r, const Result &z, size_t idx, bool en) {
    if (idx >= z.peaks.size())
        return summary(r, z, en);
    auto &e = z.peaks[idx];
    auto &f = r.frames[e.peak];
    auto a = evidence(r, z, idx);
    ostringstream o;
    if (r.demo)
        o << (en ? "Demo data" : "Демонстрационные данные") << "\n";
    o << "P1  T" << f.thread << "  ·  " << num(f.t / 1000, 3) << " s   " << num(f.ms) << " ms   "
      << (en ? "baseline " : "обычно ") << num(e.baseline) << " ms";
    if (e.hang)
        o << (en ? "  Hang" : "  Зависание");
    if (e.repeating)
        o << (en ? "  Periodic" : "  Периодический");
    o << "\n"
      << (a.lead < 0 ? label(-1, en) : (en ? "Repeated association · " : "Повторяемая связь · ") + label(a.lead, en));
    o << "\n" << (en ? "Episodes vs normal windows" : "Эпизоды и обычные окна");
    for (int k = 0; k < Kinds; k++)
        if (a.value[k] > 0 && k != Load) {
            o << "\n" << label(k, en) << " ";
            if (k == Mark)
                o << num(a.offset, 0) << " ms";
            else if (k == Audio || k == L3 || k == Fault || k == Evict || k == Dwm)
                o << (en ? "event" : "событие");
            else
                o << num(a.value[k]) << " ms";
            if ((k == Dpc || k == Isr) && a.modules[k]) {
                auto m = a.modules[k];
                o << "  " << (m <= DriverNames.size() ? string(DriverNames[m - 1]) : "M" + to_string(m));
            }
            if (k != Mark)
                o << "  ·  " << a.count[k] << "/" << a.episodes << " vs " << a.control[k] << "/" << a.controls;
        }
    if (a.value[Load])
        o << "\nNVML   " << num(a.value[Load], 0) << (en ? "% · 1 Hz, background only" : "% · 1 Гц, только общий фон");
    double periodic = 0;
    size_t count = 0;
    for (auto &p : z.peaks)
        if (p.repeating) {
            periodic += p.extra;
            ++count;
        }
    if (count)
        o << "\n"
          << (en ? "Periodic peaks " : "Периодические пики ") << count << " / " << z.peaks.size() << "   +"
          << num(periodic) << " ms";
    o << "\n" << (en ? "No data (source or field unavailable)" : "Нет данных (источник или поле недоступны)") << " — ";
    for (int k = 0; k < Kinds; k++)
        if (!(r.coverage & (1u << k)))
            o << label(k, en) << "  ";
    if (incomplete(r))
        o << "\n" << (en ? "Incomplete trace." : "В записи есть пропуски.");
    if (a.lead >= 0)
        o << "\n"
          << (en ? "Counterevidence: " : "Против связи — ") << a.control[a.lead] << "/" << a.controls
          << (en ? " normal windows with signal, " : " обычных окон с признаком, ") << a.episodes - a.count[a.lead]
          << (en ? " episodes without it." : " эпизодов без него.");
    o << "\n"
      << (en ? "Timing alone cannot establish causality. Global events may be unrelated."
             : "Совпадение по времени не доказывает причину. Системные события могут быть посторонними.");
    o << "\n" << advice(a.lead, en);
    return o.str();
}
} // namespace lab
