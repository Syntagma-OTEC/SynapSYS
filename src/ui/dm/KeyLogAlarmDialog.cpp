#include "KeyLogAlarmDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/Typography.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/dialogs/DevicePopupParts.h"
#include "src/ui/shell/Overlay.h"
#include "src/prefs/DateTimeFormat.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::network::KeyLogStore;
namespace keylog = synapsys::network::keylog;

namespace {
    /** @brief The pop-up's card: as wide as Share your contact's, the overlay's 8 px padding and 1 px border off each side. */
    constexpr int kWidth = 520 - 2 * 8 - 2;

    /** @return @p bytes as hex in groups of 8, so a line can break between them. */
    QString grouped(const QByteArray& bytes) {
        const QString hex = QString::fromLatin1(bytes.toHex());
        QStringList groups;
        for (qsizetype i = 0; i < hex.size(); i += 8) groups << hex.mid(i, 8);
        return groups.join(QLatin1Char(' '));
    }

    /** @return The first and last 8 hex digits of @p bytes, the rest left out. */
    QString shortened(const QByteArray& bytes) {
        const QString hex = QString::fromLatin1(bytes.toHex());
        return hex.size() <= 16 ? hex : hex.left(8) + QChar(0x2026) + hex.right(8);
    }

    /** @return When, as the app writes a date and a time. */
    QString when(qint64 ms) {
        const QDateTime at = QDateTime::fromMSecsSinceEpoch(ms);
        const auto& format = DateTimeFormat::instance();
        return format.formatDate(at.date()) + QLatin1Char(' ') + format.formatTime(at.time());
    }

    /** @brief The confirm pop-up's card: narrower, the same overlay padding and border. */
    constexpr int kConfirmWidth = 440 - 2 * 8 - 2;

    /** @return Its own title, with the cross beside it, as the device pop-ups open. */
    synapsys::ui::OverlayOptions popUpOptions() {
        synapsys::ui::OverlayOptions options;
        options.heading = false;
        return options;
    }

    /** @return The cross that closes a pop-up, 32 px. */
    QPushButton* closeCross(QDialog* dialog) {
        auto* cross = new QPushButton(dialog);
        cross->setObjectName(QStringLiteral("devicePopupClose"));
        cross->setFixedSize(32, 32);
        cross->setIcon(synapsys::ui::themedIcon(u"close"));
        cross->setIconSize(QSize(16, 16));
        cross->setToolTip(QCoreApplication::translate("KeyLogAlarmDialog", "button.close"));
        cross->setAccessibleName(cross->toolTip());
        cross->setAutoDefault(false);
        QObject::connect(cross, &QPushButton::clicked, dialog, &QDialog::reject);
        return cross;
    }
}

QVBoxLayout* KeyLogAlarmDialog::setUp(const QString& title, const QString& iconColor) {
    setObjectName(QStringLiteral("keyLogAlarmDialog"));
    setWindowTitle(title);
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // The title after the shield (red, or amber), with the cross beside it.
    auto* head = new QHBoxLayout;
    head->setSpacing(10);
    auto* icon = new QLabel(this);
    icon->setFixedSize(20, 20);
    icon->setPixmap(synapsys::ui::iconPixmap(u"shield-alert", 20, synapsys::theme::ThemeColors::instance().color(iconColor),
                                             devicePixelRatioF()));
    auto* heading = synapsys::ui::plainLabel(new QLabel(title, this));
    heading->setObjectName(QStringLiteral("devicePopupTitle"));
    heading->setWordWrap(true);
    head->addWidget(icon, 0, Qt::AlignVCenter);
    head->addWidget(heading, 1);
    head->addWidget(closeCross(this), 0, Qt::AlignTop);
    v->addLayout(head);
    return v;
}

KeyLogAlarmDialog::KeyLogAlarmDialog(const KeyLogStore::Contradiction& c, const QString& viaName, int others,
                                     const QString& serverName, const QString& fingerprint, QWidget* parent)
    : QDialog(parent), proof_(QString::fromUtf8(QJsonDocument(c.toEvidence()).toJson(QJsonDocument::Indented))), id_(c.id) {
    QVBoxLayout* v = setUp(tr("label.keyLogDetailsTitle"), QStringLiteral("danger"));

    // What it means, and why the two cannot both be true.
    QString why;
    switch (c.reason) {
        case KeyLogStore::Reason::Fork:  why = tr("label.keyLogReasonFork"); break;
        case KeyLogStore::Reason::Proof: why = tr("label.keyLogReasonProof"); break;
        case KeyLogStore::Reason::Range: why = tr("label.keyLogReasonRange"); break;
    }
    const QString introText = serverName.isEmpty() ? tr("label.keyLogDetailsIntro") : tr("label.keyLogDetailsIntroLinked").arg(serverName);
    auto* intro = synapsys::ui::plainLabel(new QLabel(introText + QLatin1Char(' ') + why, this));
    intro->setObjectName(QStringLiteral("devicePopupText"));
    intro->setWordWrap(true);
    v->addWidget(intro);

    // The two heads: the one held here, and the one that disagreed.
    v->addWidget(headBox(tr("label.keyLogHeldHead"), c.held));
    const QString otherHead = !viaName.isEmpty() ? tr("label.keyLogPeerHead").arg(viaName)
                            : serverName.isEmpty() ? tr("label.keyLogServerHead") : tr("label.keyLogLinkedHead").arg(serverName);
    v->addWidget(headBox(otherHead, c.other));

    // Where it came from, and that it stays here unless copied.
    QStringList notes;
    if (!serverName.isEmpty()) notes << tr("label.keyLogLinkedServer").arg(serverName, fingerprint);
    notes << (viaName.isEmpty() ? tr("label.keyLogFoundSelf").arg(when(c.foundMs)) : tr("label.keyLogFoundPeer").arg(viaName, when(c.foundMs)));
    notes << tr("label.keyLogNotSent");
    if (others > 0) notes << tr("label.keyLogOthers").arg(others + 1);
    v->addWidget(synapsys::ui::devicePopupNotes(notes, this));

    // Mark as resolved on its own at the left: it is not the way out of the pop-up.
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    resolve_ = new QPushButton(tr("button.markResolved"), this);
    resolve_->setProperty("class", "secondary");
    resolve_->setAutoDefault(false);
    buttons->addWidget(resolve_);
    buttons->addStretch(1);
    auto* close = new QPushButton(tr("button.close"), this);
    close->setProperty("class", "secondary");
    close->setAutoDefault(false);
    copy_ = new QPushButton(tr("button.copyProof"), this);
    copy_->setObjectName(QStringLiteral("devicePopupConfirm"));
    copy_->setAutoDefault(false);

    // As wide as the longer of its two words, so "Copied" does not move the other button.
    copy_->setMinimumWidth(std::max(copy_->sizeHint().width(),
                                    QFontMetrics(copy_->font()).horizontalAdvance(tr("button.proofCopied")) + 32));
    buttons->addWidget(close);
    buttons->addWidget(copy_);
    v->addLayout(buttons);

    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(copy_, &QPushButton::clicked, this, &KeyLogAlarmDialog::copyProof);
    connect(resolve_, &QPushButton::clicked, this, &KeyLogAlarmDialog::askResolve);
}

KeyLogAlarmDialog::KeyLogAlarmDialog(const keylog::SignedHead& held, const keylog::SignedHead& waiting, qint64 sinceMs,
                                     int failures, QWidget* parent)
    : QDialog(parent), danger_(false) {
    QVBoxLayout* v = setUp(tr("label.keyLogUnprovenDetailsTitle"), QStringLiteral("warning-icon"));

    // What the server owes, and what it may mean that it does not pay it.
    auto* intro = synapsys::ui::plainLabel(new QLabel(tr("label.keyLogUnprovenIntro") + QLatin1Char(' ') + tr("label.keyLogUnprovenWhy"), this));
    intro->setObjectName(QStringLiteral("devicePopupText"));
    intro->setWordWrap(true);
    v->addWidget(intro);

    v->addWidget(headBox(tr("label.keyLogHeldHead"), held));
    v->addWidget(headBox(tr("label.keyLogUnprovenHead"), waiting));

    // Since when, how often it failed, and that it is asked again on its own.
    const QStringList notes{ tr("label.keyLogUnprovenSince").arg(when(sinceMs), QString::number(failures)),
                             tr("label.keyLogUnprovenRetry"), tr("label.keyLogUnprovenNotSent") };
    v->addWidget(synapsys::ui::devicePopupNotes(notes, this));

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* close = new QPushButton(tr("button.close"), this);
    close->setObjectName(QStringLiteral("devicePopupConfirm"));
    close->setAutoDefault(false);
    buttons->addWidget(close);
    v->addLayout(buttons);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
}

void KeyLogAlarmDialog::askResolve() {
    // A second pop-up over this one: what it means, Cancel or Mark as resolved.
    auto* confirm = new QDialog;
    confirm->setObjectName(QStringLiteral("keyLogResolveDialog"));
    confirm->setWindowTitle(tr("label.keyLogResolveTitle"));
    confirm->setFixedWidth(kConfirmWidth);
    auto* v = new QVBoxLayout(confirm);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    auto* head = new QHBoxLayout;
    head->setSpacing(10);
    auto* heading = synapsys::ui::plainLabel(new QLabel(confirm->windowTitle(), confirm));
    heading->setObjectName(QStringLiteral("devicePopupTitle"));
    heading->setWordWrap(true);
    head->addWidget(heading, 1);
    head->addWidget(closeCross(confirm), 0, Qt::AlignTop);
    v->addLayout(head);

    auto* text = synapsys::ui::plainLabel(new QLabel(tr("label.keyLogResolveText"), confirm));
    text->setObjectName(QStringLiteral("devicePopupText"));
    text->setWordWrap(true);
    v->addWidget(text);
    v->addWidget(synapsys::ui::devicePopupNotes({ tr("label.keyLogResolveOnlyThis"), tr("label.keyLogResolveCopyFirst") }, confirm));

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("button.cancel"), confirm);
    cancel->setProperty("class", "secondary");
    cancel->setAutoDefault(false);
    auto* go = new QPushButton(tr("button.markResolvedConfirm"), confirm);
    go->setObjectName(QStringLiteral("devicePopupConfirm"));
    go->setAutoDefault(false);
    buttons->addWidget(cancel);
    buttons->addWidget(go);
    v->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, confirm, &QDialog::reject);
    connect(go, &QPushButton::clicked, confirm, &QDialog::accept);

    // Confirmed: this pop-up goes too. Closed meanwhile: nothing happens.
    QPointer<KeyLogAlarmDialog> self(this);
    const QString id = id_;
    connect(confirm, &QDialog::accepted, this, [self, id] {
        if (!self) return;
        emit self->resolveConfirmed(id);
        self->accept();
    });
    synapsys::ui::Overlay::open(confirm, window(), popUpOptions());
}

QWidget* KeyLogAlarmDialog::headBox(const QString& title, const keylog::SignedHead& h) {
    auto* box = new QFrame(this);
    box->setObjectName(QStringLiteral("keyLogHead"));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(12, 10, 12, 10);
    v->setSpacing(6);

    auto* name = synapsys::ui::plainLabel(new QLabel(title, box));
    name->setObjectName(QStringLiteral("keyLogHeadTitle"));
    name->setWordWrap(true);
    v->addWidget(name);

    // Size, root, when, signature: the values in a monospace face, selectable, as they are signed.
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(synapsys::theme::textSize(synapsys::theme::Text::FinePrint));
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(4);
    grid->setColumnStretch(1, 1);
    const QList<QPair<QString, QString>> rows{
        { tr("label.keyLogSize"), QString::number(h.size) },
        { tr("label.keyLogRoot"), grouped(h.root) },
        { tr("label.keyLogSigned"), when(h.timestampMs) },
        { tr("label.keyLogSignature"), shortened(h.signature) },
    };
    for (int row = 0; row < rows.size(); ++row) {
        auto* field = synapsys::ui::plainLabel(new QLabel(rows.at(row).first, box));
        field->setObjectName(QStringLiteral("keyLogHeadField"));
        auto* value = synapsys::ui::plainLabel(new QLabel(rows.at(row).second, box));
        value->setObjectName(QStringLiteral("keyLogHeadValue"));
        value->setFont(mono);
        value->setWordWrap(true);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        value->setMinimumWidth(0);
        grid->addWidget(field, row, 0, Qt::AlignTop);
        grid->addWidget(value, row, 1);
    }
    v->addLayout(grid);
    return box;
}

void KeyLogAlarmDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!danger_) return;

    // The card the overlay put this in takes the red border, as a key mismatch's does (board OpenContactLink).
    for (QWidget* up = parentWidget(); up; up = up->parentWidget()) {
        if (up->objectName() != QLatin1String("overlayCard")) continue;
        if (!up->property("danger").toBool()) {
            up->setProperty("danger", true);
            up->style()->unpolish(up);
            up->style()->polish(up);
        }
        break;
    }
}

void KeyLogAlarmDialog::copyProof() {
    QGuiApplication::clipboard()->setText(proof_);

    // Said on the button for a moment.
    copy_->setText(tr("button.proofCopied"));
    QPointer<QPushButton> button = copy_;
    QTimer::singleShot(1600, this, [button] {
        if (button) button->setText(tr("button.copyProof"));
    });
}
