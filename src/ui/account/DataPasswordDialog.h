/** @file DataPasswordDialog.h @brief The password before "Download my data": what the archive holds, the field, Download. */
#pragma once

#include "src/ui/base/dialogs/PasswordConfirmDialog.h"

namespace synapsys::network { class SocketManager; }
namespace synapsys::controller { class AuthController; class DataDownload; }

/** @brief Asks for the password, then has the download ask the server; closes once the server took the request. */
class DataPasswordDialog : public synapsys::ui::PasswordConfirmDialog {
    Q_OBJECT
public:
    /** @brief The archive goes to @p path; the password to @p auth, the answer from @p download, an ended connection from @p socketManager. */
    DataPasswordDialog(synapsys::controller::AuthController& auth, synapsys::controller::DataDownload& download,
                       synapsys::network::SocketManager& socketManager, const QString& path, QWidget* parent = nullptr);

protected:
    void submit(const QString& password) override;

private:
    synapsys::controller::AuthController& auth_;
    synapsys::controller::DataDownload& download_;
    QString path_;
};
