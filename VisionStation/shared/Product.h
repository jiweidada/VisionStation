#pragma once

#include <string>

namespace vision {
// 产品编号也是 Modbus 保持寄存器 30 的值。原四孔盘仍使用独立的协议和算法。
enum class Product { Round = 0, Pico = 1, Charger = 2, Soic16 = 3, Lqfp48 = 4 };

struct ProductSpec {
    Product product;
    const char *key;
    const char *name;
    int capacity; // 每盘固定槽位数，空槽也要拍
    int width, height;
    double fieldWidth; // 载盘上表面处的视野宽度，单位 mm
};

const ProductSpec &spec(Product product);
Product productByName(const std::string &name);
} // namespace vision
