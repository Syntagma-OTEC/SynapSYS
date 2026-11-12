#include "CallComparePanel.h"

#include "src/ui/PlainText.h"
#include "src/ui/components/elements/FirstContact/FirstContactParts.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

CallComparePanel::CallComparePanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("callComparePanel"));

    // 18 px inside, 12 px between the parts (board CallCompare).
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 18, 18, 18);
    v->setSpacing(12);

    title_ = synapsys::ui::plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("callCompareTitle"));
    title_->setWordWrap(true);
    v->addWidget(title_);

    text_ = synapsys::ui::plainLabel(new QLabel(this));
    text_->setObjectName(QStringLiteral("callCompareText"));
    text_->setWordWrap(true);
    v->addWidget(text_);

    grid_ = new synapsys::ui::SafetyWordsGrid(2, 15.0 / 16.0, this);
    v->addWidget(grid_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    differ_ = new QPushButton(tr("button.theyDiffer"), this);
    differ_->setProperty("class", "secondary");
    differ_->setAutoDefault(false);
    match_ = new QPushButton(tr("button.theyMatch"), this);
    match_->setObjectName(QStringLiteral("devicePopupConfirm"));
    match_->setAutoDefault(false);
    buttons->addWidget(differ_);
    buttons->addWidget(match_);
    v->addLayout(buttons);
    v->addStretch(1);

    // They differ: the warning, and Close in place of the two answers.
    connect(differ_, &QPushButton::clicked, this, [this] {
        if (differs_) {
            emit closed();
            return;
        }
        showDiffer(true);
    });
    connect(match_, &QPushButton::clicked, this, &CallComparePanel::matched);
}

void CallComparePanel::open(const QString& peerName, const QStringList& words, bool askedByPeer) {
    peerName_ = peerName;
    askedByPeer_ = askedByPeer;
    grid_->setWords(words);
    showDiffer(false);
}

void CallComparePanel::setColumns(int columns) {
    grid_->setColumns(columns);
}

QStringList CallComparePanel::words() const {
    return grid_->words();
}

void CallComparePanel::showDiffer(bool differ) {
    differs_ = differ;

    // One call each: a name holding "%2" stays a name.
    title_->setText(askedByPeer_ ? tr("label.peerWantsToCompare").arg(peerName_) : tr("label.compareSafetyWords"));
    text_->setText(differ ? tr("label.compareDiffer") : tr("label.compareIntro").arg(peerName_));
    text_->setProperty("warning", differ);
    text_->style()->unpolish(text_);
    text_->style()->polish(text_);

    differ_->setText(differ ? tr("button.close") : tr("button.theyDiffer"));
    match_->setVisible(!differ);
}
