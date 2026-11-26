/**
 * @file DevicePrivateFile.h
 * @brief A plain JSON file only this device's user may read or write, written whole or not at all.
 * @author SashexSRB
 */

#pragma once

#include <QJsonDocument>
#include <QString>

namespace synapsys::utils::DevicePrivateFile {

    /** @return The JSON @p path holds; null when there is none or it does not parse. */
    QJsonDocument read(const QString& path);

    /** @brief Writes @p json to @p path whole or not at all, its owner's alone; false when it could not. */
    bool write(const QString& path, const QJsonDocument& json);
}
