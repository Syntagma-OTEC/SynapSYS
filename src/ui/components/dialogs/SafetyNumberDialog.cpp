#include "SafetyNumberDialog.h"

#include "src/network/ContactLink.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/FirstContact/FirstContactParts.h"
#include "src/utils/DateTimeFormat.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
    /** @brief The board's width of the pop-up's card: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 560 - 2 * 8 - 2;

    // Broken into rows: sixteen groups on one line is a wall of hex people lose
    // their place in, which is when they give up and click the button anyway.
    QString wrapForReading(const QString& safetyNumber) {
        const QStringList groups = safetyNumber.split(QLatin1Char(':'));
        QStringList lines;
        for (int i = 0; i < groups.size(); i += 4)
            lines << QStringList(groups.mid(i, 4)).join(QLatin1Char(' '));
        return lines.join(QLatin1Char('\n'));
    }
}

SafetyNumberDialog::SafetyNumberDialog(const QString& peerName, const QString& safetyNumber, bool alreadyVerified,
                                       qint64 verifiedAtMs, Purpose purpose, QWidget* parent)
    : QDialog(parent), verified_(alreadyVerified)
{
    setObjectName(QStringLiteral("safetyNumberDialog"));
    // One call each: a name holding "%2" stays a name.
    setWindowTitle(tr("label.safetyWordsTitle").arg(peerName));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // The title, with the cross beside it.
    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* title = synapsys::ui::plainLabel(new QLabel(windowTitle(), this));
    title->setObjectName(QStringLiteral("devicePopupTitle"));
    title->setWordWrap(true);
    auto* cross = new QPushButton(this);
    cross->setObjectName(QStringLiteral("devicePopupClose"));
    cross->setFixedSize(32, 32);
    cross->setIcon(synapsys::ui::themedIcon(u"close"));
    cross->setIconSize(QSize(16, 16));
    cross->setToolTip(tr("label.closeButton"));
    cross->setAccessibleName(cross->toolTip());
    cross->setAutoDefault(false);
    head->addWidget(title, 1);
    head->addWidget(cross, 0, Qt::AlignTop);
    v->addLayout(head);

    auto* intro = synapsys::ui::plainLabel(new QLabel(
        purpose == Purpose::HeldRequest ? tr("label.safetyWordsRequestIntro").arg(peerName)
                                        : tr("label.safetyWordsIntro").arg(peerName), this));
    intro->setObjectName(QStringLiteral("devicePopupText"));
    intro->setWordWrap(true);
    v->addWidget(intro);

    // The words, or the number they stand for.
    views_ = new QStackedWidget(this);
    views_->setObjectName(QStringLiteral("safetyWordsViews"));
    grid_ = new synapsys::ui::SafetyWordsGrid(4, 17.0 / 16.0, views_);
    grid_->setWords(synapsys::network::contact::safetyWords(safetyNumber));
    views_->addWidget(grid_);

    auto* number = new QLabel(wrapForReading(safetyNumber), views_);
    number->setObjectName(QStringLiteral("safetyNumberBox"));
    number->setTextFormat(Qt::PlainText);
    number->setAlignment(Qt::AlignCenter);
    number->setWordWrap(true);
    number->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(synapsys::theme::textSize(synapsys::theme::Text::Label));
    number->setFont(mono);
    views_->addWidget(number);
    v->addWidget(views_);

    // Shown in place of the words, and back.
    toggle_ = new QPushButton(this);
    toggle_->setObjectName(QStringLiteral("safetyWordsToggle"));
    toggle_->setProperty("class", "link");
    toggle_->setCursor(Qt::PointingHandCursor);
    toggle_->setAutoDefault(false);
    auto* toggleRow = new QHBoxLayout;
    toggleRow->addWidget(toggle_);
    toggleRow->addStretch(1);
    v->addLayout(toggleRow);
    connect(toggle_, &QPushButton::clicked, this, [this] { showNumber(views_->currentIndex() == 0); });
    showNumber(false);

    // Where it stands: not yet (the keys pinned all the same), or since when.
    auto* status = new QHBoxLayout;
    status->setSpacing(8);
    auto* statusIcon = new QLabel(this);
    statusIcon->setObjectName(QStringLiteral("safetyStatusIcon"));
    statusIcon->setFixedSize(14, 14);
    auto* statusText = synapsys::ui::plainLabel(new QLabel(this));
    statusText->setObjectName(QStringLiteral("safetyStatus"));
    statusText->setWordWrap(true);
    const auto& colors = synapsys::theme::ThemeColors::instance();
    if (alreadyVerified) {
        statusText->setProperty("verified", true);
        const QString when = verifiedAtMs > 0
            ? DateTimeFormat::instance().formatDate(QDateTime::fromMSecsSinceEpoch(verifiedAtMs).date()) : QString();
        statusText->setText(when.isEmpty() ? tr("label.safetyWordsVerified").arg(peerName)
                                           : tr("label.safetyWordsVerifiedOn").arg(peerName, when));
        statusIcon->setPixmap(synapsys::ui::iconPixmap(u"shield-check", 14, colors.color(QStringLiteral("success-text")), devicePixelRatioF()));
    } else {
        statusText->setText(purpose == Purpose::HeldRequest ? tr("label.safetyWordsRequestStatus") : tr("label.safetyWordsNotVerified"));
        statusIcon->setPixmap(synapsys::ui::iconPixmap(u"alert-circle", 14, colors.color(QStringLiteral("text-muted")), devicePixelRatioF()));
    }
    status->addWidget(statusIcon, 0, Qt::AlignTop);
    status->addWidget(statusText, 1);
    v->addLayout(status);

    // Close, and They match or Remove verification.
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* close = new QPushButton(tr("label.closeButton"), this);
    close->setProperty("class", "secondary");
    close->setAutoDefault(false);
    confirm_ = new QPushButton(alreadyVerified ? tr("button.removeVerification") : tr("button.theyMatch"), this);
    confirm_->setObjectName(QStringLiteral("devicePopupConfirm"));
    if (alreadyVerified) confirm_->setProperty("class", "secondary");
    buttons->addWidget(close);
    buttons->addWidget(confirm_);
    v->addLayout(buttons);

    connect(confirm_, &QPushButton::clicked, this, [this, alreadyVerified] {
        verified_ = !alreadyVerified;
        accept();
    });

    // Rejected, so the caller leaves the stored state alone rather than
    // rewriting it with what it already was.
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(cross, &QPushButton::clicked, this, &QDialog::reject);
}

QStringList SafetyNumberDialog::words() const {
    return grid_->words();
}

void SafetyNumberDialog::showNumber(bool number) {
    views_->setCurrentIndex(number ? 1 : 0);
    toggle_->setText(number ? tr("button.showSafetyWords") : tr("button.showSafetyNumber"));

    // As tall as what it shows, not as the taller of the two.
    for (int i = 0; i < views_->count(); ++i)
        views_->widget(i)->setSizePolicy(QSizePolicy::Preferred, i == views_->currentIndex() ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    views_->adjustSize();
    updateGeometry();
}
