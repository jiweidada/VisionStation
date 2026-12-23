#pragma once

#include "Image.h"
#include "Product.h"
#include <optional>
#include <string>

namespace vision {
// 两类检测项目可单独调试。生产默认同时检查，两类共用一张原图和一次分拣回执。
enum class InspectionMode { Defect, Measure, Both };

const char *modeName(InspectionMode mode);

// 仿真配方的示例公差，单位 mm。每批启动时复制一份，避免中途切换影响判定。
struct Tolerances {
    double span;    // 板上安装孔中心距或两排引脚外跨距
    double pitch;   // 相邻引脚中心距
    double offset;  // USB 偏位或单脚弯曲
};
Tolerances defaultsFor(Product product);

struct Recipe {
    Product product = Product::Round;
    InspectionMode mode = InspectionMode::Defect;
    Tolerances limits{};
};
Recipe makeRecipe(Product product, InspectionMode mode);
void validate(const Recipe &recipe);

struct Finding {
    std::string code;
    std::string text;
    Point pixel; // 原图上的定位点，左上为原点
    int pin = 0;
};

struct Measurement {
    std::string name;
    double nominal, lower, upper;
    std::optional<double> value; // 无法定位参考点时留空，不能用 0 冒充量测值
    bool passed() const { return value && *value >= lower && *value <= upper; }
};

struct UnitResult {
    bool present = true;
    std::vector<Finding> findings;
    std::vector<Measurement> measurements;
    bool passed() const;
    std::string summary() const;
};

// 每张近照只判一件，函数不接收文件名、盘号或样本标签。
UnitResult inspectUnit(const Image &image, const Recipe &recipe, Image &marked);
} // namespace vision
