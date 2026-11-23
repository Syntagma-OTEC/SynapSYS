#include "RecoveryStep.h"
#include "src/theme/Typography.h"

#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/crypto/SecretWipe.h"
#include "src/ui/pages/startup/RecoveryDetailsPage.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QEvent>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QShowEvent>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {
    /** @brief The card's widest, as the board draws it; narrower windows get less. */
    constexpr int kMaxWidth = 860;

    /** @brief The narrowest it gets: one column of codes with their numbers. */
    constexpr int kMinWidth = 340;

    /** @brief From this width of the card the two kinds of secret sit side by side. */
    constexpr int kSideBySide = 640;

    /** @brief From this width the account ID sits on its heading's line; below, under it, whole. */
    constexpr int kIdOnOneLine = 600;

    /** @return The system's fixed-width font, for what has to be copied letter for letter: at reading size, heavier. */
    QFont monospace() {
        QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPixelSize(synapsys::theme::textSize(synapsys::theme::Text::Body));
        font.setWeight(QFont::DemiBold);
        return font;
    }

    /** @brief A labelled box of one kind of secret: its heading, what it is for, and its grid. */
    QFrame* secretBox(QLabel*& heading, QLabel*& info, QGridLayout*& grid, QWidget* parent) {
        auto* box = new QFrame(parent);
        box->setObjectName("stepSecretBox");
        auto* v = new QVBoxLayout(box);
        v->setContentsMargins(18, 16, 18, 16);
        v->setSpacing(10);

        auto* top = new QVBoxLayout;
        top->setSpacing(3);
        heading = new QLabel(box);
        heading->setObjectName("stepBoxHeading");
        info = new QLabel(box);
        info->setObjectName("stepBoxInfo");
        info->setWordWrap(true);
        top->addWidget(heading);
        top->addWidget(info);
        v->addLayout(top);

        grid = new QGridLayout;
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(6);
        v->addLayout(grid);
        v->addStretch(1);
        return box;
    }
}

RecoveryStep::RecoveryStep(QWidget* parent) : QFrame(parent) {
    setObjectName("loginStepCard");
    setMaximumWidth(kMaxWidth);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(28, 22, 28, 22);
    v->setSpacing(12);

    title_ = new QLabel(this);
    title_->setObjectName("loginStepTitle");
    title_->setAlignment(Qt::AlignHCenter);
    subtitle_ = new QLabel(this);
    subtitle_->setObjectName("loginStepSubtitle");
    subtitle_->setAlignment(Qt::AlignHCenter);
    auto* heads = new QVBoxLayout;
    heads->setSpacing(4);
    heads->addWidget(title_);
    heads->addWidget(subtitle_);
    v->addLayout(heads);

    // Said first: nothing here can be shown again.
    auto* note = new QFrame(this);
    note->setObjectName("stepWarning");
    auto* noteRow = new QHBoxLayout(note);
    noteRow->setContentsMargins(12, 9, 12, 9);
    noteRow->setSpacing(10);
    auto* noteIcon = new QLabel(note);
    noteIcon->setPixmap(synapsys::ui::tintedIcon(u"warning", QStringLiteral("warning-icon")).pixmap(16, 16));
    warning_ = new QLabel(note);
    warning_->setObjectName("stepWarningText");
    warning_->setWordWrap(true);
    warning_->setTextFormat(Qt::RichText);
    noteRow->addWidget(noteIcon, 0, Qt::AlignTop);
    noteRow->addWidget(warning_, 1);
    v->addWidget(note);

    // The account ID on one line, with its copy button.
    auto* idBox = new QFrame(this);
    idBox->setObjectName("stepIdBox");
    auto* idRow = new QHBoxLayout(idBox);
    idRow->setContentsMargins(14, 10, 14, 10);
    idRow->setSpacing(14);
    idHeading_ = new QLabel(idBox);
    idHeading_->setObjectName("stepBoxHeading");
    id_ = synapsys::ui::plainLabel(new QLabel(idBox));
    id_->setObjectName("stepIdValue");
    id_->setFont(monospace());
    id_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    id_->setWordWrap(true);
    copyId_ = new QPushButton(idBox);
    copyId_->setProperty("class", "secondary");
    connect(copyId_, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(accountId_); });
    idRow->addWidget(idHeading_);
    idRow->addWidget(id_, 1);
    idRow->addWidget(copyId_, 0, Qt::AlignLeft);
    idRow_ = idRow;
    v->addWidget(idBox);

    // The codes and the phrase, side by side while there is room.
    auto* cards = new QHBoxLayout;
    cards->setSpacing(12);
    cards->addWidget(secretBox(codesHeading_, codesInfo_, codesGrid_, this), 1);
    cards->addWidget(secretBox(phraseHeading_, phraseInfo_, phraseGrid_, this), 1);
    cardsRow_ = cards;
    v->addLayout(cards);

    auto* actions = new QHBoxLayout;
    actions->setSpacing(14);
    save_ = new QPushButton(this);
    save_->setProperty("class", "secondary");
    saved_ = new QCheckBox(this);
    next_ = new QPushButton(this);
    next_->setObjectName("stepNext");
    next_->setEnabled(false);
    actions->addWidget(save_);
    actions->addWidget(saved_);
    actions->addStretch(1);
    actions->addWidget(next_);
    v->addSpacing(2);
    v->addLayout(actions);

    connect(save_, &QPushButton::clicked, this, [this] {
        RecoveryDetailsPage::saveDetails(this, false, accountId_, backupCodes_, mnemonic_);
    });
    connect(saved_, &QCheckBox::toggled, next_, &QPushButton::setEnabled);
    connect(next_, &QPushButton::clicked, this, [this] {
        if (saved_->isChecked()) emit finished();
    });

    retranslate();
}

void RecoveryStep::fillGrid(QGridLayout* grid, const QStringList& values, QWidget* parent) {
    while (QLayoutItem* item = grid->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    // Down the first column, then the second, so they read in order.
    const int rows = (values.size() + 1) / 2;
    for (int i = 0; i < values.size(); ++i) {
        auto* cell = new QFrame(parent);
        cell->setObjectName("stepCell");
        // Never squeezed shorter than its words: the page scrolls instead.
        cell->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        auto* row = new QHBoxLayout(cell);
        row->setContentsMargins(10, 6, 10, 6);
        row->setSpacing(8);
        auto* number = new QLabel(QString::number(i + 1), cell);
        number->setObjectName("stepCellNumber");
        number->setFixedWidth(16);
        // The codes and the words were made on this device: shown as text, never as markup.
        auto* value = synapsys::ui::plainLabel(new QLabel(values[i], cell));
        value->setObjectName("stepCellValue");
        value->setFont(monospace());
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        row->addWidget(number);
        row->addWidget(value, 1);
        grid->addWidget(cell, i % rows, i / rows);
    }
}

void RecoveryStep::setDetails(const QString& accountId, const QStringList& backupCodes, const QStringList& mnemonic,
                              int step, int steps, bool ownerSetup) {
    // Copies of their own, so clearDetails() overwrites buffers no one else holds.
    const auto own = [](const QString& value) { return QString(value.constData(), value.size()); };
    accountId_ = own(accountId);
    backupCodes_.clear();
    mnemonic_.clear();
    for (const QString& value : backupCodes) backupCodes_ << own(value);
    for (const QString& value : mnemonic) mnemonic_ << own(value);
    step_ = step;
    steps_ = steps;
    ownerSetup_ = ownerSetup;

    id_->setText(accountId_);
    fillGrid(codesGrid_, backupCodes_, this);
    fillGrid(phraseGrid_, mnemonic_, this);
    saved_->setChecked(false);
    next_->setEnabled(false);
    retranslate();
}

void RecoveryStep::clearDetails() {
    // The widgets first, so nothing on screen still holds the text; then the
    // buffers themselves are overwritten, not a copy of them.
    id_->clear();
    fillGrid(codesGrid_, {}, this);
    fillGrid(phraseGrid_, {}, this);
    saved_->setChecked(false);

    for (QStringList* list : { &backupCodes_, &mnemonic_ })
        for (QString& value : *list) synapsys::crypto::wipeShared(value);
    synapsys::crypto::wipeShared(accountId_);
    backupCodes_.clear();
    mnemonic_.clear();
}

void RecoveryStep::retranslate() {
    title_->setText(tr("label.title"));
    // One call: the numbers never take each other's places.
    subtitle_->setText((ownerSetup_ ? tr("label.ownerStep") : tr("label.step"))
                           .arg(QString::number(step_), QString::number(steps_)));
    warning_->setText(tr("label.warning"));
    idHeading_->setText(tr("label.accountId"));
    copyId_->setText(tr("button.copy"));
    codesHeading_->setText(tr("label.codesHeading"));
    codesInfo_->setText(tr("label.codesInfo"));
    phraseHeading_->setText(tr("label.phraseHeading"));
    phraseInfo_->setText(tr("label.phraseInfo"));
    save_->setText(tr("button.save"));
    saved_->setText(tr("label.saved"));
    next_->setText(tr("button.next"));
}

void RecoveryStep::fitTo(int available) {
    // Never narrower than a code and its number: past that the page scrolls across.
    setFixedWidth(std::clamp(available, kMinWidth, kMaxWidth));
    refit();
}

void RecoveryStep::refit() {
    // Set here rather than left to the page, which may have measured the card
    // before its width and the theme's fonts were final, and kept that height.
    if (!layout() || width() <= 0) return;
    const int need = layout()->totalHeightForWidth(width());
    if (need > 0 && need != height()) setFixedHeight(need);
}

bool RecoveryStep::event(QEvent* event) {
    const bool result = QFrame::event(event);
    if (event->type() == QEvent::LayoutRequest) refit();
    return result;
}

void RecoveryStep::showEvent(QShowEvent* event) {
    QFrame::showEvent(event);
    refit();
}

void RecoveryStep::resizeEvent(QResizeEvent* event) {
    QFrame::resizeEvent(event);
    cardsRow_->setDirection(width() < kSideBySide ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    // Never cut off: it has to be copied letter for letter.
    idRow_->setDirection(width() < kIdOnOneLine ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

void RecoveryStep::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QFrame::changeEvent(event);
}
