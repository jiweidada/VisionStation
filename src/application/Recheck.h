#pragma once
#include <QString>
#include <functional>

namespace station {
// 仅使用本机库中已完成批次的原始输入。返回独立复检批次的运行标识。
QString recheck(const QString &file, const QString &output, const QString &key, qint64 version,
                const std::function<void(int,int)> &progress = {});
} // namespace station
