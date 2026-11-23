/**
 * @file ListTemplates.h
 * @brief The list templates every server has: a roadmap, a bug tracker, weekly chores and hiring.
 * @author SashexSRB
 *
 * Each is written as a kept one is (model::lists::templateFrom()), in this
 * language: its columns, labels and a few sample items to start from.
 */

#pragma once

#include <QJsonObject>
#include <QVector>

namespace synapsys::utils {

    /** @return The built-in list templates, named in this language. */
    QVector<QJsonObject> builtInListTemplates();
}
