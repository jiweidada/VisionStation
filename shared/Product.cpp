#include "Product.h"
#include <array>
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
} // namespace vision
