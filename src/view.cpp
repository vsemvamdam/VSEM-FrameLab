#include "view.hpp"
namespace lab {
namespace {
constexpr unsigned bg = 0x101317, bar = 0x15191e, panel = 0x1b2027, edge = 0x2d343e, sub = 0xa3afbc, ink = 0xf0f4f7,
                   mint = 0x53dfc2, shade = 0x173c38, gold = 0xffbe65, red = 0xff736b;
}
void View::draw(Paint &p) {
    hits.clear();
    auto t = [&](float x, float y, float w, string s, float size = 15, unsigned color = ink, int weight = 400,
                 int align = 0) { p.text(x, y, w, size + 10, s, size, color, weight, align); };
    auto rect = [&](float x, float y, float w, float h, unsigned color = panel, float r = 12) {
        p.box(x, y, w, h, color, r);
    };
    auto line = [&](float x, float y, float u, float v, unsigned c = edge, float thick = 1) {
        p.line(x, y, u, v, c, thick);
    };
    auto action = [&](int id, float x, float y, float w, float h) {
        hits.push_back({id, x, y, w, h});
        if (focus == id)
            line(x + 7, y + h - 3, x + w - 7, y + h - 3, gold, 2);
    };
    auto btn = [&](int id, float x, float y, float w, string s, int style = 0, float h = 36) {
        bool over = hover == id;
        unsigned c = style == 1 ? mint : style == 2 ? shade : style == 3 ? red : 0x29303a;
        if (over)
            c = style == 1 ? 0x8af6da : style == 3 ? 0xff9994 : 0x394553;
        rect(x, y, w, h, c, 8);
        p.text(x + 5, y, w - 10, h, s, h >= 45 ? 17 : 14,
               style == 1 || style == 3 ? bg
               : style == 2             ? mint
                                        : ink,
               600, 1);
        action(id, x, y, w, h);
    };
    auto tile = [&](float x, float y, float w, string title, string val, string note, unsigned col = ink) {
        rect(x, y, w, 106);
        t(x + 17, y + 10, w - 28, title, 14, sub);
        t(x + 16, y + 31, w - 24, val, 29, col, 600);
        t(x + 17, y + 75, w - 24, note, 13, sub);
    };

    rect(0, 0, 1160, 760, bg, 0);
    rect(0, 0, 1160, 70, bar, 0);
    line(0, 69, 1160, 69);
    for (int i = 0; i < 3; i++)
        line(31 + 9 * i, 47, 40 + 9 * i, 24, i == 2 ? ink : mint, 5);
    t(77, 20, 169, "VSEM FrameLab", 19, ink, 650);
    string tabs[] = {tr("Запись", "Record"), tr("Разбор", "Review"), tr("Сравнение", "Compare"),
                     tr("Самопроверка", "Self-check")};
    float x = 266;
    for (int i = 0; i < 4; i++) {
        float w = i < 2 ? 110 : i == 2 ? 145 : 175;
        if (page == i + 1)
            line(x + 12, 68, x + w - 12, 68, mint, 3);
        t(x, 22, w, tabs[i], 16, page == i + 1 ? mint : hover == i + 1 ? ink : sub, 600, 1);
        action(i + 1, x, 8, w, 55);
        x += w;
    }
    if (capturing || waiting) {
        rect(869, 29, 11, 11, capturing ? red : gold, 6);
        t(889, 21, 127, clock, 17, ink, 600);
    } else
        t(875, 23, 148, tr("Локально", "Offline"), 14, sub, 500, 2);
    btn(Lang, 1050, 17, 76, en ? "RU" : "EN");
    auto graph = [&](float gx, float gy, float ww, float hh, bool realtime) {
        rect(gx, gy, ww, hh);
        t(gx + 20, gy + 13, 370,
          tr("Время кадра", "Frame time") + "   /   " +
              (realtime               ? "Present"
               : shown                ? "Display"
               : run->axis == CPU     ? "CPU"
               : run->axis == Display ? "Display"
                                      : "Present"),
          17, ink, 600);
        float left = gx + 60, right = gx + ww - 28, top = gy + 70, bottom = gy + hh - 36;
        if (!realtime) {
            btn(Context, gx + ww - 491, gy + 10, 140, tr("−5 с  /  +2 с", "−5 s  /  +2 s"), context ? 2 : 0, 31);
            btn(ShowDisplay, gx + ww - 338, gy + 10, 136,
                shown ? tr("К интервалам", "Primary axis") : tr("На экране", "Displayed"), shown ? 2 : 0, 31);
            btn(ZoomOut, gx + ww - 187, gy + 10, 40, "−", 0, 31);
            btn(ZoomFit, gx + ww - 141, gy + 10, 70, num(zoom, 1) + "×", 0, 31);
            btn(ZoomIn, gx + ww - 65, gy + 10, 40, "+", 0, 31);
        } else
            t(gx + ww - 230, gy + 15, 205, tr("Последние 7 секунд", "Last 7 seconds"), 14, sub, 400, 2);
        auto &fs = realtime ? live : run->frames;
        double end = fs.empty() ? 1 : max(1., fs.back().t);
        if (!realtime && !result.valid.empty()) {
            end = 1;
            for (auto i : result.valid)
                end = max(end, fs[i].t);
        }
        if (realtime) {
            hi = max(7000., end);
            lo = hi - 7000;
        } else {
            double span = end / zoom;
            lo = clamp(center - span / 2., 0., max(0., end - span));
            hi = lo + span;
        }
        if (!realtime && context) {
            lo = max(0., center - 5000);
            hi = min(end, center + 2000);
            if (hi <= lo)
                hi = lo + 1;
        }
        auto xpos = [&](double u) { return left + float((u - lo) / (hi - lo)) * (right - left); };
        int width = int(right - left);
        vector<double> bins(width + 1);
        auto sample = [&](const Frame &v) {
            if (v.t < lo || v.t > hi || (v.flags & Skip))
                return;
            int k = clamp(int(xpos(v.t) - left), 0, width);
            bins[k] = max(bins[k], !realtime && shown ? double(v.shown) : v.ms);
        };
        if (realtime)
            for (auto &v : fs)
                sample(v);
        else
            for (auto i : (shown ? display : result).valid)
                sample(fs[i]);
        double highest = *max_element(bins.begin(), bins.end()), maxY = max(8., ceil(highest * 1.1 / 4.) * 4);
        auto ypos = [&](double v) { return bottom - float(v / maxY) * (bottom - top); };
        for (int i = 0; i <= 4; i++) {
            float y = ypos(i * maxY / 4);
            line(left, y, right, y);
            t(gx + 4, y - 11, 44, num(i * maxY / 4, 0), 12, sub, 400, 2);
        }
        for (int j = 0; j <= 6; j++) {
            float x = left + (right - left) * j / 6;
            t(x - 36, bottom + 5, 72, num((lo + (hi - lo) * j / 6) / 1000, 2), 12, sub, 400, 1);
        }
        t(gx + 12, gy + 15, ww - 535, "ms", 13, sub, 400, 2);
        float lx = 0, ly = 0;
        for (int i = 0; i <= width; i++)
            if (bins[i] > 0) {
                float x = left + i, y = ypos(bins[i]);
                line(x, bottom, x, y, 0x1f4444);
                if (lx && x - lx < 18)
                    line(lx, ly, x, y, mint, 1.6f);
                else
                    line(x, y, x + 1, y, mint, 2);
                lx = x;
                ly = y;
            }
        if (!realtime) {
            auto &peaks = (shown ? display : result).peaks;
            vector<float> labels;
            for (size_t i = 0; i < peaks.size(); i++) {
                auto &v = fs[peaks[i].peak];
                if (v.t < lo || v.t > hi)
                    continue;
                double val = shown ? v.shown : v.ms;
                float x = xpos(v.t), y = ypos(val);
                unsigned col = val >= 30 ? red : gold;
                line(x, bottom, x, y, col, 2.2);
                rect(x - 4, y - 4, 8, 8, col, 4);
                if (labels.size() < 8 &&
                    none_of(labels.begin(), labels.end(), [&](float l) { return abs(l - x) < 65; })) {
                    labels.push_back(x);
                    t(clamp(x - 36, left - 14, right - 61), y - 29, 72, num(val, 1), 14, col, 650, 1);
                }
            }
            if (!shown && sel < peaks.size()) {
                float x = xpos(fs[peaks[sel].peak].t);
                if (x >= left && x <= right)
                    line(x - 3, top, x - 3, bottom, sub);
            }
            for (auto &e : run->signals)
                if (e.kind == Mark && e.t >= lo && e.t <= hi)
                    line(xpos(e.t), top, xpos(e.t), bottom, 0x9d95ff, 1.5);
            action(Chart, left, top - 22, right - left, bottom - top + 25);
        }
        if (highest <= 0)
            t(left, top + (bottom - top) * .4f, right - left,
              realtime ? tr("Ожидание кадров игры", "Waiting for game frames")
                       : tr("Нет данных для этой шкалы", "No samples on this axis"),
              16, sub, 400, 1);
    };
    auto title = [&](string a) { t(32, 90, 506, a, 27, ink, 650); };
    if (page == Rec) {
        title(tr("Запись кадров", "Frame capture"));
        btn(Open, 811, 91, 157, tr("Открыть файл", "Open file"));
        btn(Sample, 980, 91, 148, tr("Демо", "Try demo"), 2);
        rect(32, 150, 330, 553);
        t(54, 169, 270, tr("Источник", "Target"), 18, ink, 600);
        btn(Profile, 54, 216, 286,
            cs ? tr("Профиль   /   CS2", "Profile   /   CS2")
               : tr("Профиль   /   Любая игра", "Profile   /   Any game"),
            2, 42);
        btn(Pick, 54, 269, 286, target + "   ▾", 0, 42);
        t(54, 323, 286,
          cs ? tr("Можно запустить игру позже", "You can start CS2 later")
             : tr("Выберите запущенную игру", "Select a running game"),
          13, sub);
        line(54, 371, 339, 371);
        t(54, 389, 276, tr("Параметры", "Options"), 17, ink, 600);
        btn(Detail, 54, 433, 286,
            full ? tr("Трассировка   /   Расширенная", "Trace   /   Detailed")
                 : tr("Трассировка   /   Базовая", "Trace   /   Basic"),
            full ? 2 : 0, 40);
        btn(Hot, 54, 484, 286,
            hot ? tr("Метка   /   Ctrl + Alt + F9", "Mark   /   Ctrl + Alt + F9")
                : tr("Горячая клавиша   /   Выкл.", "Hotkey   /   Off"),
            hot ? 2 : 0, 40);
        btn(Second, 54, 535, 286, tr("Второй монитор", "Second monitor"), 0, 40);
        btn(Record, 54, 618, 286,
            capturing || waiting ? tr("Остановить", "Stop") : tr("Начать запись", "Start recording"),
            capturing || waiting ? 3 : 1, 58);
        tile(380, 150, 236, tr("Время записи", "Elapsed"), clock, tr("минуты и секунды", "minutes and seconds"),
             capturing ? red : ink);
        double sum = 0;
        int n = 0;
        for (auto it = live.rbegin(); it != live.rend() && it->t >= live.back().t - 1000; it++)
            if (!(it->flags & Skip)) {
                sum += it->ms;
                n++;
            }
        tile(633, 150, 236, "FPS", sum ? num(n * 1000 / sum, 1) : "—", tr("среднее за 1 с", "1 s average"), mint);
        tile(886, 150, 242, "ETW",
             capturing ? tr("Запись", "Live")
             : waiting ? tr("Ожидание", "Waiting")
                       : tr("Пауза", "Idle"),
             full ? "Present + System" : "PresentData 2.3.1");
        graph(380, 273, 748, 321, true);
        rect(380, 611, 748, 92);
        rect(400, 633, 9, 9, capturing ? mint : sub, 5);
        t(421, 622, 680,
          source.empty() ? tr("Источник проверяется при старте", "Provider access checked at start") : source, 16, ink,
          550);
        t(421, 654, 680,
          tr("Без оверлея. Сверните окно для минимальной нагрузки.", "No overlay. Minimise for a lighter capture."), 14,
          sub);
    } else if (page == Review && !run) {
        title(tr("Разбор записи", "Review"));
        rect(32, 150, 1096, 545);
        t(140, 320, 880, tr("Откройте или перетащите CSV или JSON", "Open or drop a CSV or JSON file"),
          23, ink, 600, 1);
        btn(Open, 370, 392, 200, tr("Выбрать файл", "Open file"), 1, 48);
        btn(Sample, 590, 392, 200, tr("Демо", "Try demo"), 0, 48);
    } else if (page == Review) {
        auto &s = (shown ? display : result).s;
        title(run->demo ? tr("Демонстрационные данные", "Demo data") : tr("Разбор записи", "Review"));
        btn(Open, 560, 91, 119, tr("Открыть", "Open"));
        btn(ExcludeRange, 689, 91, 145, tr("Исключить", "Exclude"));
        btn(Save, 844, 91, 131, tr("Сохранить", "Save"));
        btn(Export, 985, 91, 143, tr("Экспорт", "Export"), 1);
        tile(32, 146, 206, tr("Средний FPS", "Average FPS"), num(s.avg, 1),
             to_string(s.n) + tr(" кадров", " frames") + "   /   " + num(s.duration / 1000, 1) + " s", mint);
        tile(253, 146, 206, tr("Медиана, мс", "Median, ms"), num(s.med), "P95   " + num(s.p95) + " ms");
        tile(474, 146, 206, "P99, ms", num(s.p99), "P99.9   " + num(s.p999) + " ms");
        tile(695, 146, 206, "1% low", num(s.low, 1), "0.1% low   " + num(s.low01, 1));
        tile(916, 146, 212, tr("Эпизоды / мин", "Episodes / min"), num(s.rate, 1),
             "+ " + num(s.excess, 1) + " ms   ·   max " + num(s.worst, 1), gold);
        graph(32, 267, 1096, 206, false);
        rect(32, 488, 332, 218);
        t(50, 499, 211, tr("Топ эпизодов", "Top episodes"), 17, ink, 600);
        btn(Prev, 270, 497, 35, "‹", 0, 29);
        btn(Next, 311, 497, 35, "›", 0, 29);
        for (size_t i = 0; i < min<size_t>(3, result.peaks.size()); i++) {
            auto &e = result.peaks[i];
            auto &f = run->frames[e.peak];
            float y = 537 + i * 51;
            rect(46, y, 304, 44, i == sel ? shade : 0x232a32, 7);
            t(59, y + 8, 95, num(f.t / 1000, 3) + " s", 15, i == sel ? mint : ink, 600);
            t(150, y + 8, 104,
              e.hang        ? tr("Зависание", "Hang")
              : e.repeating ? tr("Повтор", "Periodic")
                            : "#" + to_string(i + 1),
              13, sub);
            t(239, y + 7, 97, num(f.ms, 1) + " ms", 16, f.ms >= 30 ? red : gold, 600, 2);
            action(Row + int(i), 46, y, 304, 44);
        }
        if (result.peaks.empty())
            t(50, 556, 284, tr("Пики не обнаружены", "No peaks detected"), 15, sub);
        rect(380, 488, 748, 218);
        t(399, 498, 434,
          shown ? tr("Показанные кадры · отдельная шкала", "Display intervals · separate axis")
                : (ev.lead >= 0 ? tr("Связь · ", "Association · ") : "") + label(ev.lead, en),
          18, ink, 600);
        btn(ViewCard, 851, 497, 115, tr("Факты", "Evidence"), 0, 30);
        btn(Clip, 974, 497, 135, tr("Копировать", "Copy"), 2, 30);
        if (!result.peaks.empty() && !shown) {
            auto &e = result.peaks[sel];
            auto &f = run->frames[e.peak];
            t(400, 531, 690,
              num(f.t / 1000, 3) + " s     " + num(f.ms) + " ms   /   " + tr("обычно ", "baseline ") + num(e.baseline) +
                  " ms      +" + num(e.extra) + " ms    ·    " + to_string(sel + 1) + " / " +
                  to_string(result.peaks.size()),
              14, sub);
            int ks[] = {Ready, Gpu, Disk, Audio, Mark};
            for (int i = 0; i < 5; i++) {
                float x = 400 + 142 * i;
                int k = ks[i];
                double v = ev.value[k];
                t(x, 564, 135, i == 0 ? "CPU Ready" : i == 1 ? "GPU" : label(k, en), 13, sub);
                t(x, 585, 134,
                  v > 0 ? (k == Audio ? tr("Событие", "Event") : num(k == Mark ? ev.offset : v, 1) + " ms")
                  : (run->coverage & (1u << k)) ? "—"
                                                : tr("Нет данных", "N/A"),
                  15, v > 0 ? mint : ink, 550);
            }
            line(400, 622, 1106, 622);
            t(400, 633, 698, tr("Следующий тест", "Next test"), 13, mint, 600);
            t(400, 657, 696, advice(ev.lead, en), 16);
        } else {
            t(402, 552, 690,
              tr("Откройте «Факты» для статистики и ограничений источника.",
                 "Open Evidence for statistics and source limitations."),
              16, sub);
            t(402, 593, 690,
              tr("Время кадра не измеряет пинг или задержку мыши.",
                 "Frame time does not measure network or mouse latency."),
              15, sub);
        }
    } else if (page == AB) {
        title(tr("Что поменялось?", "What changed?"));
        btn(Tags, 764, 91, 228, tr("Условия и настройка", "Conditions & setting"), 1);
        btn(ClearAB, 1003, 91, 125, tr("Сбросить", "Reset"));
        for (int i = 0; i < 2; i++) {
            float x = 32 + i * 556;
            auto &g = i ? b : a;
            auto &c = i ? cb : ca;
            rect(x, 150, 540, 118);
            t(x + 21, 163, 300, string(i ? "B" : "A") + "   /   " + tr("Прогонов  ", "Runs  ") + to_string(g.size()),
              20, i ? gold : mint, 600);
            t(x + 21, 210, 486,
              c.map.empty() ? tr("Укажите карту и участок демки", "Set map and demo segment")
                            : c.map + "   ·   " + c.section + "   ·   " + c.setting + "  " + c.value,
              15, sub);
            btn(i ? AddB : AddA, x + 342, 164, 178, tr("+  Добавить", " +  Add runs"));
        }
        rect(32, 286, 1096, 316);
        t(58, 305, 290, tr("Показатель", "Metric"), 15, sub);
        t(332, 305, 290, tr("A    Медиана  [мин … макс]", "A    Median [min … max]"), 15, mint);
        t(646, 305, 290, tr("B    Медиана  [мин … макс]", "B    Median [min … max]"), 15, gold);
        t(949, 305, 152, "Δ B / A", 15, sub, 500, 2);
        string names[] = {tr("Медиана кадра, мс", "Median frame, ms"), "P99, ms", "1% low",
                          tr("Эпизоды в минуту", "Episodes / min"), tr("Лишние мс в минуту", "Excess ms / min")};
        for (size_t i = 0; i < 5; i++) {
            float y = 351 + i * 48;
            line(55, y - 10, 1104, y - 10);
            t(58, y, 260, names[i], 16);
            auto fmt = [](double m, double l, double h) { return num(m) + "    [ " + num(l) + " … " + num(h) + " ]"; };
            if (i < diff.metrics.size()) {
                auto m = diff.metrics[i];
                t(332, y, 300, fmt(m.a, m.amin, m.amax), 16);
                t(646, y, 300, fmt(m.b, m.bmin, m.bmax), 16);
                t(949, y, 152, delta(m), 16, ink, 600, 2);
            } else {
                t(332, y, 100, "—", 16, sub);
                t(646, y, 100, "—", 16, sub);
                t(949, y, 152, "—", 16, sub, 400, 2);
            }
        }
        rect(32, 618, 1096, 87);
        t(54, 629, 990,
          a.empty() || b.empty() ? tr("Добавьте прогоны обоих вариантов", "Add runs to both groups")
                                 : verdict(diff.verdict, en),
          19, ink, 600);
        t(54, 665, 1022,
          (a.empty() || b.empty() ? tr("От 3 прогонов на вариант.", "At least 3 runs per group.")
                                 : reason(diff.issue, en)) +
              tr("    Прогрев ", "    Warmup ") + num(warmup / 1000, 1) +
              " s    /    " + tr("Общее окно ", "Matched window ") + num(diff.window / 1000, 1) + " s",
          14, sub);
    } else {
        title(tr("Самопроверка", "Self-check"));
        btn(Refresh, 776, 91, 148, tr("Обновить", "Refresh"));
        btn(Settings, 935, 91, 193, tr("Детектор", "Detector"), 2);
        rect(32, 150, 1096, 316);
        size_t i = 0;
        for (auto &s : info) {
            if (i >= 7)
                break;
            t(56, 169 + i * 40, 1045, s, 16, i == 0 ? ink : sub, i == 0 ? 600 : 450);
            i++;
        }
        rect(32, 482, 1096, 104);
        t(55, 495, 1020, loadInfo.empty() ? tr("Запись ещё не измерялась", "No capture measurement yet") : loadInfo, 17,
          ink, 550);
        t(55, 536, 1020,
          source.empty() ? tr("Подробности ETW появятся при запуске захвата", "ETW details appear when capture starts")
                         : source,
          15, sub);
        rect(32, 602, 1096, 103);
        t(55, 613, 600, tr("Локальные записи", "Local sessions"), 17, ink, 600);
        t(55, 653, 752, folder, 14, sub);
        btn(Manage, 817, 635, 137, tr("Открыть", "Open"));
        btn(RemoveSession, 966, 635, 140, tr("Удалить", "Delete"));
    }
    string footer = status;
    if (footer.empty() && page == Review && run) {
        auto &s = (shown ? display : result).s;
        if (run->lost || run->invalid)
            footer = tr("Потери или пропуски  ", "Loss or gaps  ") + to_string(uint64_t(run->lost) + run->invalid) + "   ·   ";
        if (s.n < 1000 || s.duration < 30000)
            footer += tr("Короткая запись, low нестабильны.  ", "Short run, lows may vary.  ");
        if (s.unknown)
            footer += tr("Не все типы кадров известны.  ", "Some frame types unknown.  ");
        if (shown)
            footer += tr("Карточка относится к основной шкале.", "Card uses primary axis.");
    }
    if (footer.empty())
        footer = page == Rec && !capturing && !waiting
                     ? tr("Перетащите CSV или JSON в окно для разбора", "Drop a CSV or JSON file here to review it")
                     : tr("Данные остаются на этом ПК", "All data stays on this PC");
    t(33, 720, 912, footer, 14, sub);
    t(970, 720, 155, "FrameLab   /   1.1.3", 13, sub, 500, 2);
}
} // namespace lab
