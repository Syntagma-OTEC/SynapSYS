#include "PostAcksDialog.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) { return QCoreApplication::translate("PostAcksDialog", key); }
}

PostAcksDialog::PostAcksDialog(const QString& title, QStringList names, const QString& counted, const QString& remind,
                               bool mayRemind, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("postAcksDialog"));
    setWindowTitle(text("dialog.postAcks.title"));
    setMinimumWidth(420);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    // The post, and how far it is.
    auto* about = new QLabel(title, this);
    about->setObjectName(QStringLiteral("createChannelSection"));
    about->setTextFormat(Qt::PlainText);
    about->setWordWrap(true);
    root->addWidget(about);
    auto* count = new QLabel(counted, this);
    count->setObjectName(QStringLiteral("createChannelWhere"));
    count->setTextFormat(Qt::PlainText);
    root->addWidget(count);

    // Who has not, by name: other people's names, shown as plain text.
    names.sort(Qt::CaseInsensitive);
    auto* list = new QListWidget(this);
    list->setObjectName(QStringLiteral("postAcksList"));
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setFocusPolicy(Qt::NoFocus);
    for (const QString& name : std::as_const(names)) list->addItem(name);
    list->setMinimumHeight(180);
    root->addWidget(list, 1);

    // Nobody left: said, instead of an empty list.
    if (names.isEmpty()) {
        list->hide();
        auto* none = new QLabel(text("label.everyoneGotIt"), this);
        none->setObjectName(QStringLiteral("createChannelWhere"));
        root->addWidget(none);
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton* again = buttons->addButton(remind, QDialogButtonBox::ActionRole);
    again->setEnabled(mayRemind && !names.isEmpty());
    connect(again, &QPushButton::clicked, this, [this] {
        emit remindRequested();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}
