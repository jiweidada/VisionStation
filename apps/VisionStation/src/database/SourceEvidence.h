#pragma once

#include "batch/SourceStamp.h"
#include <filesystem>
#include <vector>
#include <QCryptographicHash>
#include <QDateTime>

namespace station {

inline QString sourceDigest(QByteArrayView data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

inline vision::SourceStamp sourceStamp(const std::filesystem::path &, const std::vector<std::uint8_t> &bytes)
{
    const QByteArrayView data(reinterpret_cast<const char *>(bytes.data()), qsizetype(bytes.size()));
    return {sourceDigest(data).toStdString(), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString(),
            data.size()};
}

} // namespace station
