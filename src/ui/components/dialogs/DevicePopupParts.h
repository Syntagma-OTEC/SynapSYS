/**
 * @file DevicePopupParts.h
 * @brief What the linked-devices pop-ups share: the bordered box of points (17d).
 * @author SashexSRB
 */

#pragma once

#include <QStringList>

class QFrame;
class QWidget;

namespace synapsys::ui {

    /**
     * @brief A box with a thin border holding points, each after a small dot, as the boards draw them.
     * @param notes The points, already translated; plain text.
     * @param parent Parent widget.
     * @return The box.
     */
    QFrame* devicePopupNotes(const QStringList& notes, QWidget* parent);

}
