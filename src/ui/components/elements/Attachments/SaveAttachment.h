/**
 * @file SaveAttachment.h
 * @brief Asks where a file from a message should go, then saves it there.
 * @author SashexSRB
 *
 * The one way a received file leaves the app: to a path the user picked,
 * under a name reduced to a plain file name, in the folder they saved to
 * last. Nothing is opened afterwards.
 */

#pragma once

#include "src/utils/MessageMarkup.h"

class QWidget;

namespace SaveAttachment {

    /**
     * @brief Asks for a path, then has AttachmentFiles decrypt the file to it.
     * @param parent Parent of the file dialog.
     * @param file The file.
     * @param dm Whether it is in a DM.
     */
    void ask(QWidget* parent, const synapsys::utils::MessageMarkup::FileAttachment& file, bool dm);

}
