#include "Features.h"
#include <algorithm>
#include <array>

namespace vision::electronics {
namespace {
struct Package {
    int count;
    double pitch;
    double span;
    double pinWidth;
};
struct Pin {
    int number;
    cv::Point2d expected;
    std::optional<cv::Point2d> root, tip;
    bool horizontal;
    bool found() const { return tip.has_value(); }
    double displacement() const {
        const auto d = *tip - *root;
        return std::abs(horizontal ? d.y : d.x);
    }
};
using Row = std::vector<Pin>;
enum Side { Bottom, Top, Left, Right };

// 在封装外周分四个独立窗口，提取发亮的金属连通域。用根部给引脚编号，
// 用远端判断弯曲和节距，避免一根弯脚被当成相邻脚或重复计数。
Row readSide(const View &v, const Package &pkg, Side side) {
    const bool horizontal = side == Left || side == Right;
    const int sign = (side == Left || side == Top) ? -1 : 1;
    const double ppm = v.ppm(-.48);
    const double edge = pkg.span * ppm * .5;
    auto point = [&](double radial, double along) {
        return horizontal ? cv::Point2d(radial, along) : cv::Point2d(along, radial);
    };
    const auto center = v.center();
    const double axis = horizontal ? center.y : center.x;
    const double outward = horizontal ? center.x : center.y;
    const double bandWidth = 1.85*ppm;
    const double length = (pkg.count - .12) * pkg.pitch * ppm;
    const auto size = point(bandWidth, length);
    const auto rect = v.roi(center + point(sign*(edge-.55*ppm),0), size.x, size.y);
    Row pins;
    for (int i=0; i<pkg.count; ++i) {
        int number = 0;
        switch (side) {
        case Left: number = i+1; break;
        case Bottom: number = (pkg.count==8 ? 0 : 12)+i+1; break;
        case Right: number = 36-i; break;
        case Top: number = (pkg.count==8 ? 16 : 48)-i; break;
        }
        auto at = center + point(sign*(edge - .48*ppm), (i-(pkg.count-1)*.5)*pkg.pitch*ppm);
        pins.push_back({number, at, {}, {}, horizontal});
    }

    cv::Mat metal;
    cv::threshold(v.gray(rect), metal, 145, 255, cv::THRESH_BINARY);
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(metal, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE, rect.tl());
    for (const auto &contour : contours) {
        if (cv::contourArea(contour) < .44 * pkg.pinWidth * ppm * ppm) continue;
        auto box = cv::boundingRect(contour);
        const int depth = horizontal ? box.width : box.height;
        if (depth < .69 * ppm || depth > 1.45 * ppm) continue;
        const int low = horizontal ? box.x : box.y;
        int outer = sign == 1 ? low + depth - 1 : low;
        int inner = sign == 1 ? low : low + depth - 1;
        // 每端取窄条内的金属像素质心。避开最外面两行倒角像素。
        auto midpoint = [&](int endpoint, int dir) -> std::optional<double> {
            int n = std::max(3, cvRound(depth*.13)), a = endpoint+dir*2, b = a+dir*(n-1);
            auto strip = horizontal ? cv::Rect(std::min(a,b),box.y,n,box.height)
                                    : cv::Rect(box.x,std::min(a,b),box.width,n);
            auto moments = cv::moments(metal(strip - rect.tl()),true);
            if (moments.m00 < n*pkg.pinWidth*ppm*.25) return {};
            return horizontal ? strip.y + moments.m01/moments.m00 : strip.x + moments.m10/moments.m00;
        };
        const auto root = midpoint(inner, sign), foot = midpoint(outer, -sign);
        if (!root || !foot) continue;
        int index = cvRound((*root-axis)/(pkg.pitch*ppm) + (pkg.count-1)*.5);
        if (index < 0 || index >= pkg.count || pins[index].found()) continue;
        if (std::abs((outer-outward)*sign-edge) > .43*ppm) continue;
        pins[index].root = point(inner, *root);
        // 坐标取外沿的半像素处，跨距不会平白缩短一个像素。
        pins[index].tip = point(outer+sign*.5, *foot);
    }
    return pins;
}

void checkDirection(View &v, bool small) {
    const double dx = small ? 3.96 : 2.587, dy = small ? .96 : 2.587;
    const int radius = cvRound((small ? .30 : .25)*v.ppm());
    const auto expected = v.pixel(-dx, small ? dy : -dy, .9);
    auto dot = [&](cv::Point2d p) {
        const auto box = v.roi(p, radius*1.8, radius*1.8);
        return cv::countNonZero(v.gray(box)>146) > box.area()*.5;
    };
    auto pos = expected;
    bool normal = dot(expected);
    if (!normal) {
        for (double sx : {-dx, dx})
            for (double sy : {-dy,dy}) {
                const auto candidate = v.pixel(sx, sy, .9);
                if (dot(candidate)) pos = candidate;
            }
        const bool rotated = pos != expected;
        v.issue(rotated ? "ORIENTATION" : "PIN1_MARK",
                rotated ? "芯片方向错误" : "一脚标记缺失", pos, 1);
    }
    cv::circle(v.overlay, pt(pos),radius+6,normal ? green : red,3,cv::LINE_AA);
}

std::optional<double> median(std::vector<double> data) {
    if (data.empty()) return {};
    std::sort(data.begin(),data.end());
    return (data[data.size()/2]+data[(data.size()-1)/2])*.5;
}

// 全部相邻节距参加公差判定，输出最小值和最大值的脚号。漏脚时该排不可作合格量测。
void dimensions(View &v, const Package &pkg, const std::vector<Row> &rows) {
    double ppm = v.ppm(-.48);
    std::vector<double> x, y;
    std::string leastPair, mostPair;
    std::optional<double> least, most;
    bool complete = true;
    for (const auto &row : rows) {
        for (int j=0; j<pkg.count; ++j) {
            const auto &a = row[j];
            if (!a.found()) { complete = false; continue; }
            if (!j || !row[j-1].found()) continue;
            const auto &b = row[j-1];
            double d = std::abs(a.horizontal ? a.tip->y-b.tip->y : a.tip->x-b.tip->x)/ppm;
            const std::string pair = " (" + std::to_string(b.number) + "-" + std::to_string(a.number) + ")";
            if (!least || d < *least) { least=d; leastPair=pair; }
            if (!most || d > *most) { most=d; mostPair=pair; }
            if (std::abs(d-pkg.pitch)>v.recipe.limits.pitch) {
                cv::line(v.overlay,pt(*b.tip),pt(*a.tip),red,4,cv::LINE_AA);
                cv::circle(v.overlay,pt(*a.tip),7,red,2,cv::LINE_AA);
            }
        }
    }
    for (int j=0; j<pkg.count; ++j) {
        if (rows[Bottom][j].found() && rows[Top][j].found())
            y.push_back((rows[Bottom][j].tip->y - rows[Top][j].tip->y)/ppm);
        if (rows.size()==4 && rows[Right][j].found() && rows[Left][j].found())
            x.push_back((rows[Right][j].tip->x - rows[Left][j].tip->x)/ppm);
    }
    int line = 0;
    auto report = [&](const std::string &name, const std::string &label, double nominal,
                      double tol, std::optional<double> value) {
        bool ok = v.measure(name,nominal,tol,value);
        v.label(label + (value ? mm(*value)+" mm" : "N/A"), v.center()+cv::Point2d(-130,-48+34*line++),
                ok ? green : red, .64);
    };
    if (!complete) {
        v.measure("引脚完整性不足，节距",pkg.pitch,v.recipe.limits.pitch,{});
        v.label("PITCH N/A", v.center()+cv::Point2d(-130,-48+34*line++),red,.64);
    } else {
        report("最小脚距"+leastPair,"P MIN   ",pkg.pitch,v.recipe.limits.pitch,least);
        report("最大脚距"+mostPair,"P MAX  ",pkg.pitch,v.recipe.limits.pitch,most);
    }
    report("纵向跨距","SPAN Y  ",pkg.span,v.recipe.limits.span,median(y));
    if (rows.size()==4) report("横向跨距","SPAN X  ",pkg.span,v.recipe.limits.span,median(x));
}
} // namespace

void inspectLeads(View &v) {
    const bool small = v.recipe.product == Product::Soic16;
    const Package pkg = small ? Package{8,1.27,6.0,.411} : Package{12,.5,9.0,.22};
    std::vector<Row> rows{readSide(v,pkg,Bottom),readSide(v,pkg,Top)};
    if (!small) {
        rows.push_back(readSide(v,pkg,Left));
        rows.push_back(readSide(v,pkg,Right));
    }
    int seen = 0;
    for (const auto &row : rows)
        for (const auto &pin : row) seen += pin.found();
    if (seen == 0) {
        const auto center = v.gray(v.roi(v.center(),v.model.width*.44,v.model.height*.35));
        if (cv::countNonZero(center>150) > center.total()*.025)
            throw std::runtime_error("存在封装字符但无法提取引脚，请检查相机和配方");
        v.absent();
        return;
    }
    for (const auto &row : rows) {
        for (const auto &p : row) {
            const auto tag = "第" + std::to_string(p.number) + "脚";
            if (!p.found()) {
                v.issue("MISSING_PIN",tag+"缺失",p.expected,p.number);
                cv::drawMarker(v.overlay,pt(p.expected),red,cv::MARKER_TILTED_CROSS,32,4);
                v.label("#"+std::to_string(p.number),p.expected+cv::Point2d(-16,37),red);
                continue;
            }
            const double deviation = p.displacement()/v.ppm(-.48);
            const bool bent = v.checkingDefects() && deviation>v.recipe.limits.offset;
            if (bent) {
                v.issue("BENT_PIN",tag+"弯曲 "+mm(deviation)+" mm",*p.tip,p.number);
                cv::circle(v.overlay,pt(*p.tip),19,red,3,cv::LINE_AA);
            }
            cv::line(v.overlay,pt(*p.root),pt(*p.tip),bent ? red : green,bent ? 5 : 2,cv::LINE_AA);
            cv::circle(v.overlay,pt(*p.tip),4,bent ? red : green,cv::FILLED,cv::LINE_AA);
        }
    }
    if (v.checkingDefects()) checkDirection(v,small);
    if (v.measuring()) dimensions(v,pkg,rows);
}
} // namespace vision::electronics
