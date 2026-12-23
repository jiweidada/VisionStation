#pragma once

#include <QIcon>
#include <QString>

class QAbstractButton;
class QLabel;

namespace stationui {
inline constexpr auto accent = "#212121";
inline constexpr auto ink = "#414141";
inline constexpr auto positive = "#087554";
inline constexpr auto negative = "#BC3446";
inline constexpr auto warning = "#955307";

QString controls();
QIcon icon(const QString &name, const QString &color = accent);
void decorate(QAbstractButton *button, const QString &name, const QString &color = accent, int size = 17);
QLabel *symbol(const QString &name, const QString &color = accent, int size = 19);
void decorateAction(QAbstractButton *button);
} // namespace stationui
