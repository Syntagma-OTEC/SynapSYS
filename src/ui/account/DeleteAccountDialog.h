/**
 * @file DeleteAccountDialog.h
 * @brief Asks, once and plainly, whether to delete the account, and what with it.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/base/dialogs/PasswordConfirmDialog.h"

class QCheckBox;
class QLabel;

/** @brief Confirms deleting the account: whether its messages go too, whether anything naming it may be kept, the password. */
class DeleteAccountDialog : public synapsys::ui::PasswordConfirmDialog {
    Q_OBJECT
public:
    /** @brief Builds the dialog. */
    explicit DeleteAccountDialog(QWidget* parent = nullptr);

signals:
    /** @brief Delete was clicked with @p password typed; @p messages and @p metadata say what goes with the account. */
    void confirmed(const QString& password, bool messages, bool metadata);

protected:
    /** @brief Hands the password and the choices out, then closes. */
    void submit(const QString& password) override;

private:
    /** @brief Rewrites the metadata note for the current choices. */
    void refreshNotes();

    QCheckBox*   messages_     = nullptr;
    QCheckBox*   metadata_     = nullptr;
    QLabel*      metadataNote_ = nullptr;
};
