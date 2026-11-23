#include "RecoveryDetailsPage.h"
#include "src/theme/Typography.h"

#include "src/ui/shell/OverlayMessages.h"
#include "src/ui/base/PlainText.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QSaveFile>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTextStream>
#include <QVBoxLayout>

namespace {
    /** @brief The body's width from which the two cards sit side by side, and the id beside its copy button. */
    constexpr int kCardsSideBySide = 640;
    constexpr int kIdBesideButton = 460;

    /** @return The system's fixed-width font, for what has to be copied letter for letter. */
    QFont monospace() {
        QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font = synapsys::theme::textFont(synapsys::theme::Text::Heading, font);
        return font;
    }

    /**
     * @brief A card of one kind of secret: heading, what it is for, and the values in two columns.
     * @param heading Filled with the heading, to be retranslated.
     * @param info Filled with the explanation, likewise.
     * @param values The codes or the words.
     * @param numbered true to number them, as the words of a phrase are.
     * @param parent The page's content.
     * @return The card.
     */
    QFrame* secretCard(QLabel*& heading, QLabel*& info, const QStringList& values, bool numbered, QWidget* parent) {
        auto* card = new QFrame(parent);
        card->setObjectName("recoveryCard");
        auto* v = new QVBoxLayout(card);
        v->setContentsMargins(18, 16, 18, 18);
        v->setSpacing(8);

        heading = new QLabel(card);
        heading->setObjectName("recoveryCardHeading");
        info = new QLabel(card);
        info->setObjectName("memberNote");
        info->setWordWrap(true);

        v->addWidget(heading);
        v->addWidget(info);
        v->addSpacing(4);

        // Down the first column, then the second, so they read in order.
        auto* grid = new QGridLayout;
        grid->setHorizontalSpacing(24);
        grid->setVerticalSpacing(6);
        const int rows = (values.size() + 1) / 2;
        for (int i = 0; i < values.size(); ++i) {
            // The codes come from the server: shown as text, never as markup.
            auto* value = synapsys::ui::plainLabel(new QLabel(numbered ? QStringLiteral("%1. %2").arg(i + 1, 2).arg(values[i]) : values[i], card));
            value->setObjectName("recoveryValue");
            value->setFont(monospace());
            value->setTextInteractionFlags(Qt::TextSelectableByMouse);
            grid->addWidget(value, i % rows, i / rows);
        }

        v->addLayout(grid);
        v->addStretch(1);
        return card;
    }
}

void RecoveryDetailsPage::resizeEvent(QResizeEvent* event) {
    Page::resizeEvent(event);

    // Side by side only while each card keeps room for its two columns, and the id room for its button.
    const int room = body()->width();
    cardsRow_->setDirection(room < kCardsSideBySide ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    if (idRow_) idRow_->setDirection(room < kIdBesideButton ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

RecoveryDetailsPage::RecoveryDetailsPage(Occasion occasion, const QString& accountId, const QStringList& backupCodes,
                                         const QStringList& mnemonic, QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::App, parent), occasion_(occasion), accountId_(accountId),
      backupCodes_(backupCodes), mnemonic_(mnemonic) {
    // Closed only by saying everything is saved.
    setClosable(false);

    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    // Across only if even the narrowest arrangement does not fit: nothing is ever cut off.
    auto* scroll = new QScrollArea(body());
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    auto* content = new QWidget;
    content->setObjectName("recoveryDetails");
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 14, 0);
    v->setSpacing(14);
    scroll->setWidget(content);
    bodyLayout->addWidget(scroll);

    warning_ = new QLabel(content);
    warning_->setObjectName("recoveryWarning");
    warning_->setWordWrap(true);
    v->addWidget(warning_);

    if (!accountId_.isEmpty()) {
        accountIdLabel_ = new QLabel(content);
        accountIdLabel_->setProperty("class", "fieldLabel");

        auto* row = new QHBoxLayout;
        auto* id = synapsys::ui::plainLabel(new QLabel(accountId_, content));
        id->setObjectName("recoveryAccountId");
        id->setFont(monospace());
        id->setTextInteractionFlags(Qt::TextSelectableByMouse);

        copyAccountId_ = new QPushButton(content);
        copyAccountId_->setProperty("class", "secondary");
        connect(copyAccountId_, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(accountId_); });

        row->addWidget(id, 1);
        row->addWidget(copyAccountId_, 0, Qt::AlignLeft);
        v->addWidget(accountIdLabel_);
        v->addLayout(row);
        idRow_ = row;
    }

    auto* cards = new QHBoxLayout;
    cardsRow_ = cards;
    cards->setSpacing(14);
    cards->addWidget(secretCard(codesHeading_, codesInfo_, backupCodes_, false, content), 1);
    if (!mnemonic_.isEmpty()) cards->addWidget(secretCard(phraseHeading_, phraseInfo_, mnemonic_, true, content), 1);
    v->addLayout(cards);
    v->addSpacing(6);

    auto* actions = new QHBoxLayout;
    save_ = new QPushButton(content);
    save_->setProperty("class", "secondary");
    done_ = new QPushButton(content);
    done_->setObjectName("stepNext");

    actions->addWidget(save_);
    actions->addStretch(1);
    actions->addWidget(done_);
    v->addLayout(actions);
    v->addStretch(1);

    connect(save_, &QPushButton::clicked, this, &RecoveryDetailsPage::saveToFile);
    connect(done_, &QPushButton::clicked, this, &RecoveryDetailsPage::requestClose);
    retranslate();
}

void RecoveryDetailsPage::setLeadLine(const QString& line) {
    leadLine_ = line;
    retranslate();
}

void RecoveryDetailsPage::retranslate() {
    const bool codesOnly = occasion_ == Occasion::NewBackupCodes;
    setTitle(occasion_ == Occasion::NewAccount     ? tr("label.dialogTitle")
           : occasion_ == Occasion::NewBackupCodes ? tr("label.newBackupCodesTitle")
                                                   : tr("label.newRecoveryTitle"));

    // After a recovery, said first: whatever the user kept from before is no use now.
    const QString warning = codesOnly ? tr("label.newBackupCodesWarning") : tr("label.warningBanner");
    QString lead = occasion_ == Occasion::ReplacedAfterRecovery ? tr("label.replacedAfterRecovery") : QString();
    if (!leadLine_.isEmpty()) lead = leadLine_.toHtmlEscaped();
    warning_->setText(lead.isEmpty() ? warning : lead + QStringLiteral("<br><br>") + warning);
    if (accountIdLabel_) accountIdLabel_->setText(tr("label.accountIdHeader"));
    if (copyAccountId_) copyAccountId_->setText(tr("button.copy"));

    codesHeading_->setText(tr("label.tabBackupCodes"));
    codesInfo_->setText(codesOnly ? tr("label.newBackupCodesInfo") : tr("label.backupCodesInfo"));
    if (phraseHeading_) {
        phraseHeading_->setText(tr("label.tabSeedPhrase"));
        phraseInfo_->setText(tr("label.seedPhraseInfo"));
    }

    save_->setText(tr("label.saveAsTxtButton"));
    done_->setText(tr("label.closeButton"));
}

void RecoveryDetailsPage::saveToFile() {
    saveDetails(this, occasion_ == Occasion::NewBackupCodes, accountId_, backupCodes_, mnemonic_);
}

void RecoveryDetailsPage::saveDetails(QWidget* parent, bool codesOnly, const QString& accountId,
                                      const QStringList& backupCodes, const QStringList& mnemonic) {
    const QString path = QFileDialog::getSaveFileName(
        parent,
        codesOnly ? tr("label.saveBackupCodesDialogTitle") : tr("label.saveCredentialsDialogTitle"),
        QDir::homePath() + (codesOnly ? QStringLiteral("/synapsys_backup_codes.txt") : QStringLiteral("/synapsys_credentials.txt")),
        tr("label.textFilesFilter"));
    if (path.isEmpty()) return;

    synapsys::ui::OverlayOptions options;
    options.scope = synapsys::ui::Scope::App;

    // The phrase and the codes open the account: readable by the owner only
    // from the first byte, and the file complete or not there at all.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        file.cancelWriting();
        synapsys::ui::showNotice(parent, QMessageBox::Warning, tr("label.errorTitle"), tr("errorMsg.fileWriteFailed"), options);
        return;
    }

    QTextStream out(&file);
    out << (codesOnly ? tr("fileExport.backupCodesHeader") : tr("fileExport.header")) << "\n";
    out << tr("fileExport.generated") << " " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
    out << "========================================\n\n";

    if (!accountId.isEmpty()) out << tr("fileExport.accountIdLabel") << "\n" << accountId << "\n\n";
    out << tr("fileExport.backupCodesLabel") << "\n";
    for (const QString& code : backupCodes)
        out << code << "\n";
    if (!mnemonic.isEmpty()) {
        out << "\n" << tr("fileExport.seedPhraseLabel") << "\n";
        out << mnemonic.join(" ") << "\n";
    }

    out << "\n========================================\n";
    out << tr("fileExport.securityWarning1") << "\n";
    out << tr("fileExport.securityWarning2") << "\n";
    out.flush();
    if (!file.commit()) {
        synapsys::ui::showNotice(parent, QMessageBox::Warning, tr("label.errorTitle"), tr("errorMsg.fileWriteFailed"), options);
        return;
    }

    synapsys::ui::showNotice(parent, QMessageBox::Information, tr("label.savedTitle"),
                             codesOnly ? tr("label.backupCodesSavedBody") : tr("label.savedBody"), options);
}
