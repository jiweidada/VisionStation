#include "Features.h"
#include <algorithm>
#include <array>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace vision {
namespace {
constexpr std::array<ProductSpec, 5> models{{
    {Product::Round, "round", "四孔零件盘", 4, 640, 480, 0},
    {Product::Pico, "pico", "Pico 开发板", 2, 1440, 600, 58.0},
    {Product::Charger, "charger", "4056 充电板", 4, 1280, 960, 27.0},
    {Product::Soic16, "soic16", "SOIC-16 芯片", 16, 1280, 800, 13.2},
    {Product::Lqfp48, "lqfp48", "LQFP-48 芯片", 12, 1024, 1024, 11.2}
}};
}

const ProductSpec &spec(Product product) { return models.at(static_cast<std::size_t>(product)); }
Product productByName(const std::string &name) {
    for (const auto &model : models)
        if (model.key == name) return model.product;
    throw std::invalid_argument("Unknown product: " + name);
}
const char *modeName(InspectionMode mode) {
    return mode==InspectionMode::Both ? "both" : mode==InspectionMode::Defect ? "defect" : "measure";
}
Tolerances defaultsFor(Product p) {
    switch (p) {
        case Product::Pico: return {.22, 0, .25};
        case Product::Charger: return {.18, 0, 0};
        case Product::Soic16: return {.18, .12, .16};
        case Product::Lqfp48: return {.15, .065, .085};
        default: return {};
    }
}
Recipe makeRecipe(Product p, InspectionMode mode) { return {p, mode, defaultsFor(p)}; }

void validate(const Recipe &r) {
    const auto required = defaultsFor(r.product);
    auto check = [](double value, double base) {
        return std::isfinite(value) && value >= 0 && (base == 0 || value > 0);
    };
    if (r.product == Product::Round || !required.span ||
        (r.mode != InspectionMode::Defect && r.mode != InspectionMode::Measure && r.mode != InspectionMode::Both) ||
        !check(r.limits.span, required.span) || !check(r.limits.pitch, required.pitch)
        || !check(r.limits.offset, required.offset))
        throw std::invalid_argument("电子件配方或公差无效");
}

bool UnitResult::passed() const {
    return present && findings.empty() &&
        std::all_of(measurements.begin(), measurements.end(), [](const auto &m) { return m.passed(); });
}

std::string UnitResult::summary() const {
    std::string line;
    auto append = [&](const std::string &s) { if (!line.empty()) line += "、"; line += s; };
    for (const auto &issue : findings) append(issue.text);
    for (const auto &m : measurements)
        if (!m.passed()) append(m.name + (m.value ? "超差" : "无法量测"));
    if (line.empty()) line = measurements.empty() ? "未检出缺陷" : "尺寸合格";
    return line;
}

UnitResult inspectUnit(const Image &image, const Recipe &recipe, Image &marked) {
    validate(recipe);
    electronics::View view(image, recipe, marked);
    if (recipe.product == Product::Pico || recipe.product == Product::Charger)
        electronics::inspectBoard(view);
    else
        electronics::inspectLeads(view);
    view.finish();
    return std::move(view.result);
}

namespace electronics {
std::string mm(double v) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(3) << v;
    return os.str();
}

View::View(const Image &image, const Recipe &config, Image &marked)
    : recipe(config), model(spec(config.product)) {
    if (!image.valid() || image.width != model.width || image.height != model.height)
        throw std::invalid_argument("图像尺寸与相机标定不符，要求 " + std::to_string(model.width) +
                                    " x " + std::to_string(model.height));
    if (&image == &marked) throw std::invalid_argument("原图和标注图不能共用缓存");
    source = cv::Mat(image.height, image.width, CV_8UC3, const_cast<unsigned char *>(image.pixels.data()));
    cv::cvtColor(source, gray, cv::COLOR_BGR2GRAY);
    cv::Scalar avg, sigma;
    cv::meanStdDev(gray, avg, sigma);
    if (avg[0] < 18 || avg[0] > 239 || sigma[0] < 4)
        throw std::runtime_error("图像曝光异常或缺乏有效内容");
    marked = image;
    overlay = cv::Mat(image.height, image.width, CV_8UC3, marked.pixels.data());
}

void View::issue(const std::string &code, const std::string &text, cv::Point2d p, int pin) {
    result.findings.push_back({code, text, {p.x, p.y}, pin});
}
void View::absent() {
    result.present = false;
    issue("EMPTY", "整件缺失", center());
    cv::rectangle(overlay, roi(center(), model.width * .74, model.height * .70), red, 4, cv::LINE_AA);
    label("EMPTY", center() + cv::Point2d(-70, 0), red, 1.15);
}
bool View::measure(const std::string &name, double nominal, double tol, std::optional<double> value) {
    result.measurements.push_back({name, nominal, nominal - tol, nominal + tol, value});
    return result.measurements.back().passed();
}
void View::label(const std::string &text, cv::Point2d p, const cv::Scalar &color, double scale) {
    int base = 0;
    auto size = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, scale, 1, &base);
    cv::Point at(std::clamp(cvRound(p.x), 8, std::max(8, model.width - size.width - 9)),
                 std::clamp(cvRound(p.y), size.height + 6, model.height - base - 6));
    cv::rectangle(overlay, at + cv::Point(-6, -size.height-5), at+cv::Point(size.width+6,base+4),
                  {36,26,17}, cv::FILLED);
    cv::putText(overlay, text, at, cv::FONT_HERSHEY_SIMPLEX, scale, color, 1, cv::LINE_AA);
}
void View::finish() {
    bool pass = result.passed();
    std::string tag = pass ? "OK" : "NG";
    for (const auto &f : result.findings) {
        if (tag.size() > 70) { tag += " ..."; break; }
        tag += "  " + f.code;
        if (f.pin) tag += " #" + std::to_string(f.pin);
    }
    label(tag, {16,24}, pass ? green : red, .66);
    cv::rectangle(overlay, {1,1}, {model.width-2,model.height-2}, pass ? green : red, 3);
}
} // namespace electronics
} // namespace vision
