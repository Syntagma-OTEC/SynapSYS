/**
 * @file DevicePrivateFile.h
 * @brief A plain JSON file only this device's user may read or write, written whole or not at all.
 * @author SashexSRB
 */

#pragma once

#include <QJsonDocument>
#include <QString>

namespace synapsys::utils::DevicePrivateFile {

    /** @return The JSON @p path holds; null when there is none or it does not parse, which also holds the file. */
    QJsonDocument read(const QString& path);

    /** @brief Keeps @p path, a file this client cannot read, from being written over while it holds what it holds now (held()), until release(). */
    void hold(const QString& path);
    bool held(const QString& path);
    void release(const QString& path);

    /** @brief Writes @p json to @p path whole or not at all, its owner's alone; false when it could not or the file is held. */
    bool write(const QString& path, const QJsonDocument& json);
}
