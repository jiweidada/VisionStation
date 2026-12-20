#pragma once

#include "Inspection.h"
#include <opencv2/imgproc.hpp>
#include <cmath>
#include <string>

namespace vision::electronics {

inline const cv::Scalar green{134, 220, 31}, red{54, 64, 249}, cyan{245, 209, 64};
inline cv::Point pt(cv::Point2d p) { return {cvRound(p.x), cvRound(p.y)}; }
std::string mm(double value);

// 所有坐标运算都基于固定镜头的工作平面，传入的是相对载盘上表面的高度。
struct View {
    const Recipe &recipe;
    const ProductSpec &model;
    cv::Mat source, gray, overlay;
    UnitResult result;
    View(const Image &image, const Recipe &config, Image &marked);
    double ppm(double z = 0) const {
        return model.width / model.fieldWidth * 159.0 / (159.0 - z);
    }
    cv::Point2d center() const { return {model.width * .5 - .5, model.height * .5 - .5}; }
    cv::Point2d pixel(double x, double y, double z = 0) const {
        return center() + cv::Point2d(x, y) * ppm(z);
    }
    cv::Rect roi(cv::Point2d c, double w, double h) const {
        return cv::Rect(cvRound(c.x - w * .5), cvRound(c.y - h * .5), cvRound(w), cvRound(h))
             & cv::Rect(0, 0, source.cols, source.rows);
    }
    bool measuring() const { return recipe.mode != InspectionMode::Defect; }
    bool checkingDefects() const { return recipe.mode != InspectionMode::Measure; }
    void issue(const std::string &code, const std::string &text, cv::Point2d p, int pin = 0);
    void absent();
    bool measure(const std::string &name, double nominal, double tol, std::optional<double> value);
    void label(const std::string &text, cv::Point2d p, const cv::Scalar &color, double scale = .55);
    void finish();
};
void inspectBoard(View &v);
void inspectLeads(View &v);
} // namespace vision::electronics
