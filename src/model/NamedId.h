/** @file NamedId.h @brief A name and its id, as lists of channels, roles, members and rooms offer them. */
#pragma once

#include <QString>
#include <QVector>

namespace synapsys::model {

    /** @brief A channel, role, member or room as a list offers it: its shown name and its id. */
    struct NamedId {
        QString name;
        quint64 id = 0;
    };
    using NamedIds = QVector<NamedId>;

}
