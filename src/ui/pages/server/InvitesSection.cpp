#include "InvitesSection.h"

#include "src/utils/DateTimeFormat.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/PlainText.h"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QDateTime>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {
    /** @brief The id of the Custom length in the group; the others are their hours. */
    constexpr int kCustom = 0;

    /** @brief How many earlier codes stay listed. */
    constexpr int kEarlierKept = 10;

    /**
     * @return The system's fixed-width font, for what has to be copied letter for letter.
     * @param scale Its size against the normal one.
     */
    QFont monospace(qreal scale) {
        QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSizeF(font.pointSizeF() * scale);
        return font;
    }

    /**
     * @brief A card with a heading over what is added to its layout.
     * @param heading The heading, already translated.
     * @param parent The section.
     * @return The card; its layout is a QVBoxLayout.
     */
    QFrame* card(const QString& heading, QWidget* parent) {
        auto* frame = new QFrame(parent);
        frame->setObjectName("inviteCard");
        auto* v = new QVBoxLayout(frame);
        v->setContentsMargins(18, 16, 18, 18);
        v->setSpacing(12);
        auto* label = new QLabel(heading, frame);
        label->setObjectName("sectionHeader");
        v->addWidget(label);
        return frame;
    }
}

InvitesSection::InvitesSection(QWidget* parent) : QWidget(parent) {
    setObjectName("invitesSection");

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(16);

    auto* intro = new QLabel(tr("label.inviteSingleUse"), this);
    intro->setObjectName("memberNote");
    intro->setWordWrap(true);
    v->addWidget(intro);

    // How long it lasts, and the button that asks for it.
    auto* create = card(tr("label.inviteValidFor"), this);
    auto* createLayout = static_cast<QVBoxLayout*>(create->layout());

    auto* chips = new QHBoxLayout;
    chips->setSpacing(6);

    lengths_ = new QButtonGroup(this);
    const QList<QPair<int, QString>> lengths = {
        {1, tr("button.invite1Hour")},   {24, tr("button.invite1Day")},   {72, tr("button.invite3Days")},
        {168, tr("button.invite1Week")}, {720, tr("button.invite30Days")}, {kCustom, tr("button.inviteCustom")},
    };
    for (const auto& [hours, text] : lengths) {
        auto* chip = new QPushButton(text, create);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        lengths_->addButton(chip, hours);
        chips->addWidget(chip);
    }

    lengths_->button(72)->setChecked(true);

    hours_ = new QSpinBox(create);
    hours_->setRange(1, 720);
    hours_->setValue(72);
    hours_->setSuffix(tr("label.hoursSuffix"));
    hours_->setVisible(false);

    chips->addWidget(hours_);
    chips->addStretch(1);
    createLayout->addLayout(chips);

    connect(lengths_, &QButtonGroup::idClicked, this, [this](int id) {
        hours_->setVisible(id == kCustom);
        if (id == kCustom) hours_->setFocus();
        else hours_->setValue(id);
    });

    create_ = new QPushButton(tr("dialog.invite.create.button"), create);
    create_->setProperty("class", "primary");
    createLayout->addWidget(create_, 0, Qt::AlignLeft);

    connect(create_, &QPushButton::clicked, this, [this] {
        create_->setEnabled(false);
        emit requestInvite(hours());
    });

    v->addWidget(create);

    // The newest code, large, or a line saying there is none yet.
    auto* latest = card(tr("label.inviteLatest"), this);
    latest_ = new QStackedWidget(latest);
    latest_->setObjectName("inviteLatest");

    auto* empty = new QLabel(tr("label.inviteEmpty"), latest_);
    empty->setObjectName("memberNote");
    empty->setWordWrap(true);
    latest_->addWidget(empty);

    auto* shown = new QWidget(latest_);
    shown->setObjectName("inviteShown");
    auto* shownLayout = new QVBoxLayout(shown);
    shownLayout->setContentsMargins(0, 0, 0, 0);
    shownLayout->setSpacing(8);

    auto* codeRow = new QHBoxLayout;
    codeRow->setSpacing(10);

    // The code is the server's text: shown as it is, never as markup.
    code_ = synapsys::ui::plainLabel(new QLabel(shown));
    code_->setObjectName("inviteCode");
    code_->setFont(monospace(1.6));
    code_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    code_->setAlignment(Qt::AlignCenter);

    copy_ = new QPushButton(tr("button.copy"), shown);
    copy_->setProperty("class", "secondary");
    connect(copy_, &QPushButton::clicked, this, [this] { copy(copy_, code_->text()); });

    codeRow->addWidget(code_, 1);
    codeRow->addWidget(copy_);
    shownLayout->addLayout(codeRow);

    expires_ = synapsys::ui::plainLabel(new QLabel(shown));
    expires_->setObjectName("memberNote");
    shownLayout->addWidget(expires_);

    latest_->addWidget(shown);
    static_cast<QVBoxLayout*>(latest->layout())->addWidget(latest_);
    v->addWidget(latest);

    // Those minted before it, while the page has been open.
    earlier_ = card(tr("label.inviteEarlier"), this);
    earlierLayout_ = new QVBoxLayout;
    earlierLayout_->setSpacing(4);
    static_cast<QVBoxLayout*>(earlier_->layout())->addLayout(earlierLayout_);
    earlier_->setVisible(false);
    v->addWidget(earlier_);
    v->addStretch(1);
}

int InvitesSection::hours() const {
    return lengths_->checkedId() == kCustom ? hours_->value() : lengths_->checkedId();
}

void InvitesSection::onInviteCreated(const QString& code, const QString& expiresAt) {
    create_->setEnabled(true);
    if (latest_->currentIndex() == 1) addEarlier(code_->text(), expires_->text());

    code_->setText(code);
    copy_->setText(tr("button.copy"));

    const QDateTime when = QDateTime::fromString(expiresAt, Qt::ISODate);
    expires_->setText(when.isValid()
        ? tr("label.inviteExpires").arg(DateTimeFormat::instance().formatDate(when.toLocalTime().date()),
                                        DateTimeFormat::instance().formatTime(when.toLocalTime().time()))
        : QString());

    latest_->setCurrentIndex(1);
    copy_->setFocus();
}

void InvitesSection::onInviteFailed(const QString& error) {
    create_->setEnabled(true);
    synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.inviteFailed.title"), error);
}

void InvitesSection::copy(QPushButton* button, const QString& code) {
    QApplication::clipboard()->setText(code);
    button->setText(tr("button.copied"));
    QTimer::singleShot(1500, button, [button] { button->setText(tr("button.copy")); });
}

void InvitesSection::addEarlier(const QString& code, const QString& expires) {
    auto* row = new QFrame(earlier_);
    row->setObjectName("inviteRow");
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(10, 6, 6, 6);
    h->setSpacing(10);

    auto* codeLabel = synapsys::ui::plainLabel(new QLabel(code, row));
    codeLabel->setObjectName("inviteRowCode");
    codeLabel->setFont(monospace(1.0));
    codeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* expiresLabel = synapsys::ui::plainLabel(new QLabel(expires, row));
    expiresLabel->setObjectName("memberNote");

    auto* copy = new QPushButton(tr("button.copy"), row);
    copy->setProperty("class", "chip");
    connect(copy, &QPushButton::clicked, this, [this, copy, code] { this->copy(copy, code); });

    h->addWidget(codeLabel);
    h->addWidget(expiresLabel, 1);
    h->addWidget(copy);

    earlierLayout_->insertWidget(0, row);
    while (earlierLayout_->count() > kEarlierKept) {
        QLayoutItem* last = earlierLayout_->takeAt(earlierLayout_->count() - 1);
        delete last->widget();
        delete last;
    }
    earlier_->setVisible(true);
}
