#include "DataPasswordDialog.h"

#include "src/controllers/session/AuthController.h"
#include "src/controllers/session/DataDownload.h"
#include "src/network/SocketManager.h"

DataPasswordDialog::DataPasswordDialog(synapsys::controller::AuthController& auth, synapsys::controller::DataDownload& download,
                                       synapsys::network::SocketManager& socketManager, const QString& path, QWidget* parent)
    : PasswordConfirmDialog(QStringLiteral("dataPasswordDialog"), tr("label.downloadDataTitle"), tr("label.downloadDataIntro"),
                            tr("label.password"), tr("button.downloadMyData"), false, parent),
      auth_(auth), download_(download), path_(path) {
    // The answer to what this dialog sent, while it is open; a connection that ends meanwhile never answers.
    connect(&download_, &synapsys::controller::DataDownload::answered, this, [this](bool ok, const QString& error) {
        if (!busy()) return;
        if (ok) finish();
        else refuse(error);
    });
    connect(&socketManager, &synapsys::network::SocketManager::connectionEnded, this, [this] {
        if (busy()) refuse(tr("label.connectionEnded"));
    });
}

void DataPasswordDialog::submit(const QString& password) {
    // One download at a time: one under way says so here.
    if (!download_.expect(path_)) return refuse(tr("label.downloadUnderWay"));
    auth_.requestDataExport(password);
}
