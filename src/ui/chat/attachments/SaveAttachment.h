/**
 * @file SaveAttachment.h
 * @brief Asks where a file from a message should go, then saves it there.
 * @author SashexSRB
 */

#pragma once

#include "src/content/MessageMarkup.h"

class QWidget;

namespace SaveAttachment {

    /** @brief Whether a file runs something of its own when it is opened. @return true for such a kind. */
    bool runsWhenOpened(const QString& fileName);

    /** @brief Asks for a path, then has AttachmentFiles decrypt the file to it. */
    void ask(QWidget* parent, const synapsys::utils::MessageMarkup::FileAttachment& file, bool dm);

}
