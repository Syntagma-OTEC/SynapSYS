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

#include "src/content/MessageMarkup.h"

class QWidget;

namespace SaveAttachment {

    /**
     * @brief Whether a file runs something of its own when it is opened.
     *
     * Programs, scripts, installers, shortcuts, disk images and the like, on
     * any of the systems the client runs on.
     *
     * @param fileName A file name or path.
     * @return true for such a kind.
     */
    bool runsWhenOpened(const QString& fileName);

    /**
     * @brief Asks for a path, then has AttachmentFiles decrypt the file to it.
     * @param parent Parent of the file dialog.
     * @param file The file.
     * @param dm Whether it is in a DM.
     */
    void ask(QWidget* parent, const synapsys::utils::MessageMarkup::FileAttachment& file, bool dm);

}
