#include "Features.h"
#include <algorithm>
#include <array>

namespace vision::electronics {
namespace {
double ratio(const cv::Mat &binary) {
    return binary.empty() ? 0.0 : double(cv::countNonZero(binary)) / binary.total();
}

// 在四个定位窗内寻找安装孔的内圈，剔除板边、字符和镀金焊盘。用实际孔心测距。
std::optional<cv::Point2d> hole(const View &v, cv::Point2d at, double radius, bool pico) {
    const auto rect = v.roi(at, radius * 3.45, radius * 3.45);
    cv::Mat mask;
    cv::threshold(v.gray(rect), mask, pico ? 128 : 144, 255, cv::THRESH_BINARY_INV);
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(mask, contours, cv::RETR_LIST, cv::CHAIN_APPROX_NONE, rect.tl());
    double best = radius * .8;
    std::optional<cv::Point2d> center;
    for (const auto &c : contours) {
        if (c.size() < 12) continue;
        const auto e = cv::fitEllipse(c);
        if (std::min(e.size.width, e.size.height) < 1.65 * radius ||
            std::max(e.size.width, e.size.height) > 2.22 * radius) continue;
        const auto d = cv::norm(cv::Point2d(e.center) - at);
        if (d < best) { center = e.center; best = d; }
    }
    return center;
}

void holePattern(View &v, bool pico) {
    const double x = pico ? 23.5 : 8.97, y = pico ? 5.7 : 6.43;
    const double z = pico ? .207 : .394;
    const double ppm = v.ppm(z), radius = (pico ? 1.05 : .84) * ppm;
    std::array<std::optional<cv::Point2d>, 4> holes;
    for (int i = 0; i < 4; ++i) {
        auto expected = v.pixel(i%2 ? x : -x, i/2 ? y : -y, z);
        auto &h = holes[i];
        h = hole(v, expected, radius, pico);
        auto p = pt(h.value_or(expected));
        cv::circle(v.overlay, p, cvRound(radius), h ? cyan : red, 2, cv::LINE_AA);
        cv::drawMarker(v.overlay, p, h ? cyan : red, cv::MARKER_CROSS, 20, 2);
    }
    auto distance = [&](int a, int b, double nominal, const char *name, const char *tag) {
        std::optional<double> actual;
        if (holes[a] && holes[b]) actual = cv::norm(*holes[a] - *holes[b]) / ppm;
        bool pass = v.measure(name, nominal, v.recipe.limits.span, actual);
        if (!actual) return;
        auto p = *holes[a], q = *holes[b];
        auto color = pass ? green : red;
        cv::line(v.overlay, pt(p), pt(q), color, 2, cv::LINE_AA);
        const auto offset = a/2 == b/2 ? cv::Point2d(-64,5) : cv::Point2d(-63,5);
        v.label(std::string(tag) + " " + mm(*actual) + " mm", (p+q)*.5 + offset, color);
    };
    distance(0,1,2*x,"上排孔距","X1");
    distance(2,3,2*x,"下排孔距","X2");
    distance(0,2,2*y,"左列孔距","Y1");
    distance(1,3,2*y,"右列孔距","Y2");
}

void picoComponents(View &v) {
    // 金属 USB 外壳的行投影可同时判断有无和垂直偏位。变更板长不会改变投影中心行。
    const auto region = v.roi(v.pixel(-23.7, 0), v.ppm()*3.8, v.ppm()*10.4);
    cv::Mat bright, rows;
    cv::threshold(v.gray(region), bright, 129, 255, cv::THRESH_BINARY);
    cv::reduce(bright, rows, 1, cv::REDUCE_AVG, CV_32F);
    // 安装孔镀金环也会产生零散峰值。只用最长的连续亮带计算外壳中心。
    int start = 0, length = 0, run = 0;
    for (int i=0; i<rows.rows; ++i) {
        run = rows.at<float>(i) > 165 ? run+1 : 0;
        if (run>length) { length=run; start=i-run+1; }
    }
    const auto center = v.pixel(-23.7,0);
    const bool present = length > v.ppm()*5.5;
    const double y = present ? region.y + start + (length-1)*.5 : center.y;
    const double offset = (y-center.y)/v.ppm(2.9);
    const bool aligned = std::abs(offset) <= v.recipe.limits.offset;
    const auto socket = v.roi({center.x,y}, 6.45*v.ppm(), 8.05*v.ppm());
    cv::rectangle(v.overlay, socket, present && aligned ? green : red, 3);
    if (!present) v.issue("USB_MISSING", "USB 接口漏装", center);
    else if (!aligned) v.issue("USB_SHIFT", "USB 垂直偏位 " + mm(offset) + " mm", {center.x,y});

    const auto pos = v.pixel(-13.5,3.5,2.7);
    const auto box = v.roi(pos, 4.25*v.ppm(), 3.1*v.ppm());
    const bool button = ratio(v.gray(box) > 156) > .33;
    cv::rectangle(v.overlay, box, button ? green : red, 3);
    if (!button) v.issue("BUTTON_MISSING", "BOOTSEL 按键漏装", pos);
}

void chargerComponents(View &v) {
    const double pitch = v.ppm(1.2);
    auto cap = v.pixel(0, 2.05, 1.2);
    auto rect = v.roi(cap, 1.55*pitch, 2.8*pitch);
    cv::Mat body;
    cv::inRange(v.source(rect), cv::Scalar(65, 110, 155), cv::Scalar(149, 183, 220), body);
    const bool capFound = ratio(body) > .55;
    cv::rectangle(v.overlay, rect, capFound ? green : red, 3);
    if (!capFound) v.issue("CAP_MISSING", "中央贴片电容漏装", cap);

    const auto ic = v.pixel(4.33, 2.66, 2.04);
    const auto box = v.roi(ic, 4.76*pitch, 3.72*pitch);
    const bool found = ratio(v.gray(box) < 91) > .60;
    // 芯片表面的圆点标识一脚。不能只按外壳的外接矩形判断正反。
    const auto dot = cv::Point2d(1.61, -1.07) * v.ppm(2.04);
    auto hasDot = [&](cv::Point2d p) {
        return ratio(v.gray(v.roi(p, .49*pitch, .49*pitch)) > 154) > .23;
    };
    const bool normal = found && hasDot(ic-dot);
    cv::rectangle(v.overlay, box, normal ? green : red, 3);
    if (!found) v.issue("IC_MISSING", "充电芯片漏装", ic);
    else {
        const bool reverse = !normal && hasDot(ic+dot);
        const auto at = reverse ? ic+dot : ic-dot;
        cv::circle(v.overlay, pt(at), 17, normal ? green : red, 2, cv::LINE_AA);
        if (reverse) v.issue("IC_REVERSED", "充电芯片装反", at, 1);
        else if (!normal) v.issue("IC_MARK", "充电芯片一脚标记异常", at, 1);
    }
}
} // namespace

void inspectBoard(View &v) {
    const bool pico = v.recipe.product == Product::Pico;
    cv::Mat hsv, mask;
    cv::cvtColor(v.source, hsv, cv::COLOR_BGR2HSV);
    if (pico) cv::inRange(hsv, cv::Scalar(65,67,65), cv::Scalar(89,255,218), mask);
    else cv::inRange(hsv, cv::Scalar(94,78,106), cv::Scalar(126,255,239), mask);
    if (ratio(mask) < .075) { v.absent(); return; }
    if (v.checkingDefects()) {
        if (pico) picoComponents(v);
        else chargerComponents(v);
    }
    if (v.measuring()) holePattern(v, pico);
}
} // namespace vision::electronics
