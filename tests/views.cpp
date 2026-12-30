#include "view.hpp"
using namespace lab;
string col(unsigned c) {
    ostringstream o;
    o << "#" << hex << setw(6) << setfill('0') << c;
    return o.str();
}
struct SVG : Paint {
    ofstream out;
    SVG(string path) : out(path) {
        out << "<svg xmlns='http://www.w3.org/2000/svg' width='1160' height='760' viewBox='0 0 1160 760'>\n";
    }
    ~SVG() { out << "</svg>"; }
    void box(float x, float y, float w, float h, unsigned c, float r) override {
        out << "<rect x='" << x << "' y='" << y << "' width='" << w << "' height='" << h << "' rx='" << r << "' fill='"
            << col(c) << "'/>\n";
    }
    void line(float x, float y, float u, float v, unsigned c, float s) override {
        out << "<path d='M" << x << " " << y << " L" << u << " " << v << "' stroke='" << col(c) << "' stroke-width='"
            << s << "'/>\n";
    }
    void text(float x, float y, float w, float h, string s, float sz, unsigned c, int wt, int align) override {
        out << "<text x='"
            << x + (align == 1   ? w / 2
                    : align == 2 ? w
                                 : 0)
            << "' y='" << y + h / 2 + sz * .35 << "' fill='" << col(c)
            << "' font-family='Segoe UI, Arial, sans-serif' font-size='" << sz << "' font-weight='" << wt
            << "' text-anchor='"
            << (align == 1   ? "middle"
                : align == 2 ? "end"
                             : "start")
            << "'>";
        for (char a : s)
            out << (a == '&' ? "&amp;" : a == '<' ? "&lt;" : string(1, a));
        out << "</text>\n";
    }
};
#ifdef _WIN32
int wmain() {
#else
int main() {
#endif
    View v;
    v.assign(make_shared<Run>(demo()));
    for (int i = 1; i <= 4; i++) {
        v.page = i;
        SVG s("view" + to_string(i) + ".svg");
        v.draw(s);
        for (auto &h : v.hits)
            if (h.x < 0 || h.y < 0 || h.x + h.w > 1160 || h.y + h.h > 760 ||
                v.hit(h.x + h.w / 2, h.y + h.h / 2) != h.id)
                return 1;
    }
    v.en = true;
    v.page = Review;
    SVG s("en.svg");
    v.draw(s);
}
