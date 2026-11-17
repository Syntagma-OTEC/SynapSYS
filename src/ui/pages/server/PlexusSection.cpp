#include "PlexusSection.h"

#include "src/network/SecureProtocol.h"
#include "src/theme/Typography.h"
#include "src/ui/Avatars.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/server/PlexusDialogs.h"
#include "src/ui/pages/server/PlexusFormat.h"
#include "src/network/PeerRef.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/TextSanitize.h"

#include <algorithm>

#include <QFontMetrics>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

using synapsys::theme::Text;
namespace plexus = synapsys::ui::plexus;

namespace {
    // The board's table (PlexusLinks): its columns, the gap between them, a row's padding and least height.
    constexpr int kColServer = 150;
    constexpr int kColFingerprint = 190;
    constexpr int kColFeatures = 150;
    constexpr int kColQueued = 90;
    constexpr int kColActions = 170;
    constexpr int kColumnGap = 10;
    constexpr int kRowPadX = 12;
    constexpr int kRowPadY = 8;
    constexpr int kRowHeight = 52;
    constexpr int kHeaderHeight = 32;

    /** @brief The least the state's words get beside the other columns before the table goes narrow... */
    constexpr int kStateLeast = 150;

    /** @brief ...and what they get first, before the fixed columns keep more of the board's widths. */
    constexpr int kStateRoomy = 220;

    /**
     * @brief The least share of the board's widths the four fixed columns keep while wide. The settings page's list
     *        takes more than the board's, so at 1280 px they come out at about 72 %; under 70 % the table goes narrow.
     */
    constexpr double kLeastColumnShare = 0.7;

    /** @brief The server's letter badge and the state's dot. */
    constexpr int kBadge = 18;
    constexpr int kBadgeRadius = 5;
    constexpr int kDot = 8;

    /** @brief The Add link card: its padding, the name field's width, the gap between fields. */
    constexpr int kCardPad = 14;
    constexpr int kNameWidth = 160;
    constexpr int kFieldGap = 8;

    /** @brief Narrower than this, the Add link fields go onto two lines. */
    constexpr int kFormOneLineFrom = 620;

    /** @brief Groups of a fingerprint shown in the table, and on each of the own fingerprint's two lines. */
    constexpr int kShortGroups = 3;
    constexpr int kOwnGroups = 8;

    /** @brief What is kept of the server's words: a link's name, its address, its last error, a feature. */
    constexpr qsizetype kErrorMax = 200;
    constexpr qsizetype kFeatureMax = 32;
    constexpr int kFeaturesMax = 16;

    /** @brief The most links and blocked servers shown: the server's hard cap. */
    constexpr int kLinksShown = 256;

    /** @brief How long Copy says Copied. */
    constexpr int kCopiedMs = 1500;

    /** @return The server's text as it is shown: no controls, at most @p max code points. */
    QString clean(const QString& text, qsizetype max) {
        return synapsys::text::leftCodePoints(synapsys::text::withoutControls(text), max).trimmed();
    }

    /**
     * @return A time the server sent, as ms since the epoch: a number of ms or of seconds, a string of either,
     *         or an ISO date; 0 for none.
     */
    qint64 msFrom(const QJsonValue& value) {
        qint64 n = 0;
        if (value.isDouble()) n = static_cast<qint64>(value.toDouble());
        else if (value.isString()) {
            bool ok = false;
            n = value.toString().toLongLong(&ok);
            if (!ok) {
                const QDateTime when = QDateTime::fromString(value.toString(), Qt::ISODate);
                return when.isValid() ? when.toMSecsSinceEpoch() : 0;
            }
        }
        if (n <= 0) return 0;

        // Seconds rather than ms: before the year 5000 in seconds is before 1973 in ms.
        return n < 100000000000LL ? n * 1000 : n;
    }

    /** @return A state as the server names it, in any case or spelling: "keyChanged", "key_changed", "KeyChanged". */
    PlexusSection::State stateNamed(const QString& name) {
        QString letters;
        for (const QChar c : name)
            if (c.isLetter()) letters.append(c.toLower());

        using State = PlexusSection::State;
        if (letters == QLatin1String("up")) return State::Up;
        if (letters == QLatin1String("unreachable") || letters == QLatin1String("down") || letters == QLatin1String("failed")
            || letters == QLatin1String("backoff")) return State::Unreachable;
        if (letters == QLatin1String("keychanged")) return State::KeyChanged;
        if (letters == QLatin1String("paused") || letters == QLatin1String("autopaused")) return State::Paused;
        if (letters == QLatin1String("blocked")) return State::Blocked;
        if (letters == QLatin1String("waiting") || letters == QLatin1String("waitingforpeer") || letters == QLatin1String("pending"))
            return State::Waiting;
        return State::Connecting;
    }

    /** @return The monospace face fingerprints are shown in, in @p role's size. */
    QFont monospace(Text role) {
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setPixelSize(synapsys::theme::textSize(role));
        return mono;
    }

    /** @return A label of plain text with an object name for the style sheet. */
    QLabel* label(const QString& text, const char* objectName, QWidget* parent) {
        auto* l = synapsys::ui::plainLabel(new QLabel(text, parent));
        l->setObjectName(QLatin1String(objectName));
        return l;
    }

    /** @return A small capitals heading, as the board's column heads and panel headings. */
    QLabel* capitals(const char* objectName, QWidget* parent) {
        // Its size, weight and spacing are the style sheet's: the badge role, spaced as the board's 0.05em.
        return label(QString(), objectName, parent);
    }

    /** @return A button of the board's rows: 32 px, its own width. */
    QPushButton* rowButton(const QString& text, const char* objectName, QWidget* parent) {
        auto* b = new QPushButton(text, parent);
        b->setObjectName(QLatin1String(objectName));
        b->setCursor(Qt::PointingHandCursor);
        b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        return b;
    }

    /** @brief Holds a widget to a width, or lets it go again with 0. */
    void holdWidth(QWidget* widget, int width) {
        if (width > 0) widget->setFixedWidth(width);
        else {
            widget->setMinimumWidth(0);
            widget->setMaximumWidth(QWIDGETSIZE_MAX);
        }
    }

    /**
     * @class LetterBadge
     * @brief A linked server's first letter on its color, as the board's 18 px rounded squares.
     */
    class LetterBadge : public QWidget {
    public:
        LetterBadge(const QString& name, QWidget* parent) : QWidget(parent), name_(name) {
            setFixedSize(kBadge, kBadge);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(synapsys::ui::avatar::colorFor(name_));
            p.drawRoundedRect(rect(), kBadgeRadius, kBadgeRadius);

            p.setPen(Qt::white);
            p.setFont(synapsys::theme::textFont(Text::Badge, font()));
            p.drawText(rect(), Qt::AlignCenter, synapsys::ui::avatar::initialOf(name_));
        }

    private:
        QString name_;
    };
}

PlexusSection::PlexusSection(QWidget* parent) : QWidget(parent) {
    setObjectName("plexusSection");

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(14);

    buildOwnCard(column);
    buildAddCard(column);
    buildTable(column);
    buildPanels(column);

    // The console's commands at the foot, as the board puts them, under whatever the list takes.
    column->addStretch(1);
    buildFooter(column);

    retranslate();
}

// --- Building ------------------------------------------------------------------------------------------------

void PlexusSection::buildAddCard(QVBoxLayout* column) {
    addCard_ = new QFrame(this);
    addCard_->setObjectName("plexusAddCard");
    auto* v = new QVBoxLayout(addCard_);
    v->setContentsMargins(kCardPad, kCardPad, kCardPad, kCardPad);
    v->setSpacing(10);

    addTitle_ = label(QString(), "plexusCardTitle", addCard_);
    v->addWidget(addTitle_);

    // Name, address and fingerprint over their errors, then Add; on two lines when narrow (see fitToWidth()).
    addGrid_ = new QGridLayout;
    addGrid_->setHorizontalSpacing(kFieldGap);
    addGrid_->setVerticalSpacing(4);

    nameLabel_ = label(QString(), "plexusFieldName", addCard_);
    addressLabel_ = label(QString(), "plexusFieldName", addCard_);
    fingerprintLabel_ = label(QString(), "plexusFieldName", addCard_);

    name_ = new QLineEdit(addCard_);
    name_->setObjectName("plexusField");
    name_->setMaxLength(plexus::kAliasMaxLength);
    name_->setFixedWidth(kNameWidth);
    address_ = new QLineEdit(addCard_);
    address_->setObjectName("plexusField");
    address_->setMaxLength(plexus::kAddressMaxLength);
    fingerprint_ = new QLineEdit(addCard_);
    fingerprint_->setObjectName("plexusField");
    fingerprint_->setProperty("mono", true);
    fingerprint_->setFont(monospace(Text::FinePrint));

    // Room for the whole fingerprint with colons between its groups, and a few spaces more.
    fingerprint_->setMaxLength(plexus::kFingerprintHexLength + 2 * 16);
    for (QLineEdit* field : { name_, address_, fingerprint_ }) {
        field->setFixedHeight(32);
        field->setMinimumWidth(std::min(field->minimumWidth(), 60));
    }
    nameLabel_->setBuddy(name_);
    addressLabel_->setBuddy(address_);
    fingerprintLabel_->setBuddy(fingerprint_);

    nameError_ = label(QString(), "plexusFieldError", addCard_);
    addressError_ = label(QString(), "plexusFieldError", addCard_);
    fingerprintError_ = label(QString(), "plexusFieldError", addCard_);
    for (QLabel* error : { nameError_, addressError_, fingerprintError_ }) {
        error->setWordWrap(true);
        error->hide();
    }

    addButton_ = rowButton(QString(), "plexusAdd", addCard_);
    connect(addButton_, &QPushButton::clicked, this, &PlexusSection::add);
    for (QLineEdit* field : { name_, address_, fingerprint_ }) {
        connect(field, &QLineEdit::returnPressed, this, &PlexusSection::add);

        // A field typed in again drops what was said about it.
        connect(field, &QLineEdit::textEdited, this, [this, field] {
            QLabel* error = field == name_ ? nameError_ : field == address_ ? addressError_ : fingerprintError_;
            error->hide();
            formError_->hide();
        });
    }
    v->addLayout(addGrid_);

    formError_ = label(QString(), "plexusFieldError", addCard_);
    formError_->setWordWrap(true);
    formError_->hide();
    v->addWidget(formError_);

    column->addWidget(addCard_);
}

void PlexusSection::buildOwnCard(QVBoxLayout* column) {
    // This server, as the other operator needs it: its whole fingerprint, grouped and selectable, and Copy.
    ownCard_ = new QFrame(this);
    ownCard_->setObjectName("plexusOwnCard");
    auto* v = new QVBoxLayout(ownCard_);
    v->setContentsMargins(kCardPad, kCardPad, kCardPad, kCardPad);
    v->setSpacing(8);

    auto* top = new QHBoxLayout;
    top->setSpacing(12);
    auto* names = new QVBoxLayout;
    names->setSpacing(2);
    ownTitle_ = label(QString(), "plexusCardTitle", ownCard_);
    ownName_ = new ElidedLabel(ownCard_);
    ownName_->setObjectName("plexusOwnText");
    ownName_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ownName_->hide();
    names->addWidget(ownTitle_);
    names->addWidget(ownName_);
    top->addLayout(names, 1);
    copy_ = rowButton(QString(), "plexusAction", ownCard_);
    connect(copy_, &QPushButton::clicked, this, &PlexusSection::copyOwnFingerprint);
    top->addWidget(copy_, 0, Qt::AlignVCenter);
    v->addLayout(top);

    // Two lines of eight groups, wrapped between groups where narrower: never cut short.
    ownFingerprintText_ = label(QString(), "plexusOwnFingerprint", ownCard_);
    ownFingerprintText_->setFont(monospace(Text::Meta));
    ownFingerprintText_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ownFingerprintText_->setWordWrap(true);   // narrower than eight groups: more lines, never cut short
    v->addWidget(ownFingerprintText_);

    ownNote_ = label(QString(), "plexusOwnText", ownCard_);
    ownNote_->setWordWrap(true);
    v->addWidget(ownNote_);
    ownCard_->hide();
    column->addWidget(ownCard_);
}

void PlexusSection::buildTable(QVBoxLayout* column) {
    table_ = new QFrame(this);
    table_->setObjectName("plexusTable");
    auto* v = new QVBoxLayout(table_);
    v->setContentsMargins(1, 1, 1, 1);
    v->setSpacing(0);

    // The column heads, as wide as the rows' cells under them; hidden while the rows are narrow.
    header_ = new QWidget(table_);
    header_->setObjectName("plexusHeader");
    header_->setAttribute(Qt::WA_StyledBackground, true);
    header_->setFixedHeight(kHeaderHeight);
    auto* h = new QHBoxLayout(header_);
    h->setContentsMargins(kRowPadX - 1, 0, kRowPadX - 1, 0);
    h->setSpacing(kColumnGap);
    for (int i = 0; i < 6; ++i) {
        QLabel* cell = capitals("plexusColumn", header_);
        headerCells_.append(cell);
        h->addWidget(cell, i == 3 ? 1 : 0);
    }
    v->addWidget(header_);

    rowsLayout_ = new QVBoxLayout;
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(0);
    v->addLayout(rowsLayout_);

    // No links yet, or the list not come yet.
    empty_ = label(QString(), "plexusEmpty", table_);
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setMinimumHeight(kRowHeight);
    empty_->setContentsMargins(kRowPadX, kRowPadY, kRowPadX, kRowPadY);
    v->addWidget(empty_);

    column->addWidget(table_);
}

void PlexusSection::buildPanels(QVBoxLayout* column) {
    // Two panels side by side on the board: the blocked servers' on the left, the blocked remote users' on the right
    // (17g-3b); one under the other when narrow (see fitToWidth()).
    panels_ = new QGridLayout;
    panels_->setHorizontalSpacing(12);
    panels_->setVerticalSpacing(12);

    blockedPanel_ = new QFrame(this);
    blockedPanel_->setObjectName("plexusPanel");
    auto* v = new QVBoxLayout(blockedPanel_);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(6);
    blockedHeading_ = capitals("plexusPanelHeading", blockedPanel_);
    v->addWidget(blockedHeading_);

    blockedList_ = new QVBoxLayout;
    blockedList_->setContentsMargins(0, 0, 0, 0);
    blockedList_->setSpacing(6);
    v->addLayout(blockedList_);

    blockedNote_ = label(QString(), "plexusPanelNote", blockedPanel_);
    blockedNote_->setWordWrap(true);
    v->addWidget(blockedNote_);

    // Any server by its fingerprint, linked or not (17h-fix, /plexus block-server).
    serverBlock_ = rowButton(QString(), "plexusPanelAction", blockedPanel_);
    connect(serverBlock_, &QPushButton::clicked, this, [this] { openServerBlock(); });
    v->addWidget(serverBlock_, 0, Qt::AlignLeft);
    v->addStretch(1);   // Beside a taller panel (17g-3b): its lines stay at the top.

    panels_->addWidget(blockedPanel_, 0, 0);

    // BLOCKED REMOTE USERS · N: name@alias with Unblock, what it does, and "Block a remote user".
    usersPanel_ = new QFrame(this);
    usersPanel_->setObjectName("plexusPanel");
    auto* u = new QVBoxLayout(usersPanel_);
    u->setContentsMargins(12, 12, 12, 12);
    u->setSpacing(6);
    usersHeading_ = capitals("plexusPanelHeading", usersPanel_);
    u->addWidget(usersHeading_);
    usersList_ = new QVBoxLayout;
    usersList_->setContentsMargins(0, 0, 0, 0);
    usersList_->setSpacing(6);
    u->addLayout(usersList_);
    usersNote_ = label(QString(), "plexusPanelNote", usersPanel_);
    usersNote_->setWordWrap(true);
    u->addWidget(usersNote_);
    userBlock_ = rowButton(QString(), "plexusAction", usersPanel_);
    connect(userBlock_, &QPushButton::clicked, this, &PlexusSection::openUserBlock);
    u->addWidget(userBlock_, 0, Qt::AlignLeft);
    u->addStretch(1);
    panels_->addWidget(usersPanel_, 0, 1);
    panels_->setColumnStretch(0, 1);
    panels_->setColumnStretch(1, 1);
    column->addLayout(panels_);
}

void PlexusSection::buildFooter(QVBoxLayout* column) {
    footer_ = new QFrame(this);
    footer_->setObjectName("plexusFooter");
    footerGrid_ = new QGridLayout(footer_);
    footerGrid_->setContentsMargins(12, 10, 12, 10);
    footerGrid_->setHorizontalSpacing(10);
    footerGrid_->setVerticalSpacing(6);

    footerLead_ = label(QString(), "plexusFooterText", footer_);
    footerCommands_ = label(QString(), "plexusFooterCommands", footer_);
    footerCommands_->setFont(monospace(Text::FinePrint));
    footerCommands_->setWordWrap(true);
    footerCommands_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    footerAudit_ = label(QString(), "plexusFooterText", footer_);
    footerAudit_->setWordWrap(true);

    column->addWidget(footer_);
}

void PlexusSection::retranslate() {
    addTitle_->setText(tr("label.plexusAddTitle"));
    nameLabel_->setText(tr("label.plexusFieldName"));
    addressLabel_->setText(tr("label.plexusFieldAddress"));
    fingerprintLabel_->setText(tr("label.plexusFieldFingerprint"));
    name_->setAccessibleName(nameLabel_->text());
    address_->setAccessibleName(addressLabel_->text());
    fingerprint_->setAccessibleName(fingerprintLabel_->text());
    addButton_->setText(tr("button.plexusAdd"));
    ownTitle_->setText(tr("label.plexusOwnTitle"));
    copy_->setText(tr("button.plexusCopy"));
    copy_->setAccessibleName(tr("button.plexusCopyFingerprint"));
    ownNote_->setText(tr("label.plexusOwnCardNote"));

    const QStringList heads{ tr("label.plexusColumnServer"), tr("label.plexusColumnFingerprint"),
                             tr("label.plexusColumnFeatures"), tr("label.plexusColumnState"),
                             tr("label.plexusColumnQueued"), QString() };
    for (int i = 0; i < headerCells_.size(); ++i) headerCells_[i]->setText(heads.value(i).toUpper());

    blockedNote_->setText(tr("label.plexusBlockedNote"));
    serverBlock_->setText(tr("button.plexusBlockServer"));
    footerLead_->setText(tr("label.plexusConsole"));
    footerCommands_->setText(QStringLiteral(
        "/plexus add | remove | pause | resume | approve | status | block-server | unblock-server | block-user | unblock-user"));
    usersNote_->setText(tr("label.plexusUsersNote").arg(home_.isEmpty() ? tr("label.plexusThisServer") : home_));
    userBlock_->setText(tr("button.plexusBlockUser"));
    footerAudit_->setText(tr("label.plexusAudited"));

    refresh();
}

// --- Showing ---------------------------------------------------------------------------------------------------

void PlexusSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);

    // The room the section gets is the scroll area's, which may be less than what wide rows hold it to.
    for (QWidget* up = parentWidget(); up; up = up->parentWidget()) {
        if (auto* area = qobject_cast<QScrollArea*>(up)) {
            area->viewport()->removeEventFilter(this);
            area->viewport()->installEventFilter(this);
            break;
        }
    }

    fitToWidth();
    fetch();
}

void PlexusSection::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitToWidth();
}

bool PlexusSection::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize && watched != this) QTimer::singleShot(0, this, &PlexusSection::fitToWidth);
    return QWidget::eventFilter(watched, event);
}

void PlexusSection::fitToWidth() {
    // The room there is: the column's, as far as the scroll area shows it.
    int room = width();
    if (QWidget* column = parentWidget()) room = std::min(room, column->maximumWidth());
    for (QWidget* up = parentWidget(); up; up = up->parentWidget()) {
        if (auto* area = qobject_cast<QScrollArea*>(up)) {
            const QMargins m = area->widget() && area->widget()->layout() ? area->widget()->layout()->contentsMargins() : QMargins();
            room = std::min(room, area->viewport()->width() - m.left() - m.right());
            break;
        }
    }

    // The actions' column: the board's width, or what the widest row's buttons need.
    int actions = kColActions;
    for (const Row& row : std::as_const(rows_)) actions = std::max(actions, row.actions->sizeHint().width());

    // The four fixed columns at the board's widths, or less of them in step while the state still gets its least.
    const int fixed = kColServer + kColFingerprint + kColFeatures + kColQueued;
    const int overhead = 2 * kRowPadX + 5 * kColumnGap + actions;
    const bool wide = static_cast<double>(room - overhead - kStateLeast) / fixed >= kLeastColumnShare;
    const double share = std::clamp(static_cast<double>(room - overhead - kStateRoomy) / fixed, kLeastColumnShare, 1.0);
    const bool changed = !placed_ || wide != wide_;
    wide_ = wide;
    placed_ = true;
    if (wide) {
        columns_[0] = static_cast<int>(kColServer * share);
        columns_[1] = static_cast<int>(kColFingerprint * share);
        columns_[2] = static_cast<int>(kColFeatures * share);
        columns_[3] = static_cast<int>(kColQueued * share);
        columns_[4] = actions;
    }

    // The column heads over the cells, as wide as they are.
    header_->setVisible(wide && !rows_.isEmpty());
    const int widths[] = { columns_[0], columns_[1], columns_[2], 0, columns_[3], columns_[4] };
    for (int i = 0; i < headerCells_.size(); ++i) holdWidth(headerCells_[i], widths[i]);

    // Rows made for the other width are made again: a label keeps sizes from the columns it was held to.
    if (changed && !rows_.isEmpty() && !rebuilding_) {
        rebuilding_ = true;
        rebuildRows();
        rebuilding_ = false;
    }
    for (Row& row : rows_) placeRow(row, wide);

    // The Add link fields: on one line, or name and address on one and the fingerprint and Add on the next.
    const bool oneLine = room - 2 * kCardPad >= kFormOneLineFrom;
    if (addGrid_->property("oneLine").isNull() || addGrid_->property("oneLine").toBool() != oneLine) {
        addGrid_->setProperty("oneLine", oneLine);
        for (QWidget* w : std::initializer_list<QWidget*>{ nameLabel_, addressLabel_, fingerprintLabel_, name_, address_, fingerprint_,
                                                          nameError_, addressError_, fingerprintError_, addButton_ })
            addGrid_->removeWidget(w);
        for (int c = 0; c < 4; ++c) addGrid_->setColumnStretch(c, 0);

        if (oneLine) {
            addGrid_->addWidget(nameLabel_, 0, 0);
            addGrid_->addWidget(addressLabel_, 0, 1);
            addGrid_->addWidget(fingerprintLabel_, 0, 2);
            addGrid_->addWidget(name_, 1, 0);
            addGrid_->addWidget(address_, 1, 1);
            addGrid_->addWidget(fingerprint_, 1, 2);
            addGrid_->addWidget(addButton_, 1, 3);
            addGrid_->addWidget(nameError_, 2, 0);
            addGrid_->addWidget(addressError_, 2, 1);
            addGrid_->addWidget(fingerprintError_, 2, 2, 1, 2);

            // The board's minmax(0, 1fr) and minmax(0, 1.4fr).
            addGrid_->setColumnStretch(1, 10);
            addGrid_->setColumnStretch(2, 14);
        } else {
            addGrid_->addWidget(nameLabel_, 0, 0);
            addGrid_->addWidget(addressLabel_, 0, 1, 1, 2);
            addGrid_->addWidget(name_, 1, 0);
            addGrid_->addWidget(address_, 1, 1, 1, 2);
            addGrid_->addWidget(nameError_, 2, 0);
            addGrid_->addWidget(addressError_, 2, 1, 1, 2);
            addGrid_->addWidget(fingerprintLabel_, 3, 0, 1, 3);
            addGrid_->addWidget(fingerprint_, 4, 0, 1, 2);
            addGrid_->addWidget(addButton_, 4, 2);
            addGrid_->addWidget(fingerprintError_, 5, 0, 1, 3);
            addGrid_->setColumnStretch(1, 1);
        }
    }

    if (!changed) return;

    // The panels: the blocked servers' in the left half, across when narrow.
    panels_->removeWidget(blockedPanel_);
    panels_->removeWidget(usersPanel_);
    if (wide) {
        panels_->addWidget(blockedPanel_, 0, 0);
        panels_->addWidget(usersPanel_, 0, 1);
    } else {
        panels_->addWidget(blockedPanel_, 0, 0, 1, 2);
        panels_->addWidget(usersPanel_, 1, 0, 1, 2);
    }

    // The footer: the commands beside "Console:" and the audit line after them, or under them when narrow.
    footerGrid_->removeWidget(footerLead_);
    footerGrid_->removeWidget(footerCommands_);
    footerGrid_->removeWidget(footerAudit_);
    footerGrid_->addWidget(footerLead_, 0, 0, Qt::AlignTop);
    footerGrid_->addWidget(footerCommands_, 0, 1);
    footerGrid_->setColumnStretch(1, 1);
    if (wide) {
        footerAudit_->setWordWrap(false);
        footerGrid_->addWidget(footerAudit_, 0, 2, Qt::AlignTop);
    } else {
        footerAudit_->setWordWrap(true);
        footerGrid_->addWidget(footerAudit_, 1, 0, 1, 2);
    }
}

void PlexusSection::placeRow(Row& row, bool wide) {
    QGridLayout* g = row.grid;

    // Placed already for this width: only the columns' widths follow it.
    if (g->count() > 0 && row.widget->property("wide").toBool() == wide) {
        if (wide) {
            holdWidth(row.server, columns_[0]);
            holdWidth(row.fingerprint, columns_[1]);
            holdWidth(row.features, columns_[2]);
            holdWidth(row.queued, columns_[3]);
            holdWidth(row.actions, columns_[4]);
        }
        return;
    }
    row.widget->setProperty("wide", wide);

    for (QWidget* w : std::initializer_list<QWidget*>{ row.server, row.fingerprint, row.features, row.state, row.queued, row.actions })
        g->removeWidget(w);
    for (int c = 0; c < 6; ++c) g->setColumnStretch(c, 0);

    if (wide) {
        // The board's columns: server, fingerprint, features, state, queued, actions.
        holdWidth(row.server, columns_[0]);
        holdWidth(row.fingerprint, columns_[1]);
        holdWidth(row.features, columns_[2]);
        holdWidth(row.queued, columns_[3]);
        holdWidth(row.actions, columns_[4]);
        g->addWidget(row.server, 0, 0);
        g->addWidget(row.fingerprint, 0, 1);
        g->addWidget(row.features, 0, 2);
        g->addWidget(row.state, 0, 3, Qt::AlignVCenter);  // only as tall as its words, so the dot meets their first line
        g->addWidget(row.queued, 0, 4);
        g->addWidget(row.actions, 0, 5);
        g->setColumnStretch(3, 1);
        row.queued->setText(row.queuedWide);
    } else {
        // Narrow: the server and its buttons, the state under them, then its fingerprint, features and queue.
        for (QWidget* w : std::initializer_list<QWidget*>{ row.server, row.fingerprint, row.features, row.queued, row.actions })
            holdWidth(w, 0);
        g->addWidget(row.server, 0, 0, 1, 3);
        g->addWidget(row.actions, 0, 3);
        g->addWidget(row.state, 1, 0, 1, 4);
        // The queue to the right end, under the buttons too: its line asks no width of the buttons' column.
        g->addWidget(row.fingerprint, 2, 0);
        g->addWidget(row.features, 2, 1);
        g->addWidget(row.queued, 2, 2, 1, 2);
        g->setColumnStretch(2, 1);
        row.queued->setText(row.queuedNarrow);
    }
}

// --- Requests ------------------------------------------------------------------------------------------------

void PlexusSection::setAllowed(bool allowed) {
    const bool gained = allowed && !allowed_;
    allowed_ = allowed;

    // Not for this viewer any more: nothing of the list stays.
    if (!allowed) {
        links_.clear();
        blocked_.clear();
        blockedUsers_.clear();
        if (userBlockDialog_) userBlockDialog_->reject();
        if (serverBlockDialog_) serverBlockDialog_->reject();
        ownFingerprint_.clear();
        loaded_ = false;
        stale_ = true;
        refresh();
        return;
    }

    if ((gained || stale_) && isVisible()) fetch();
}

void PlexusSection::fetch() {
    if (!allowed_) return;

    // One on its way at a time: a change heard meanwhile asks once more after it.
    if (fetching_) {
        fetchAgain_ = true;
        return;
    }
    fetching_ = true;
    stale_ = false;
    emit requestPlexus(MAGIC_PLEXUS_LINKS_FETCH, QJsonObject());
}

void PlexusSection::sendFor(quint32 magic, const QJsonObject& body) {
    const QString alias = body.value("alias").toString();
    busy_.insert(alias);

    // Its buttons wait for the answer.
    for (const Row& row : std::as_const(rows_))
        if (row.widget->property("alias").toString() == alias)
            for (QPushButton* b : row.actions->findChildren<QPushButton*>()) b->setEnabled(false);

    emit requestPlexus(magic, body);
}

void PlexusSection::add() {
    if (adding_ || !allowed_) return;

    // As the server takes them: a lower case name, the address as typed, the fingerprint with colons.
    const QString alias = name_->text().trimmed().toLower();
    const QString address = address_->text().trimmed();
    const QString fingerprint = plexus::fingerprintWire(fingerprint_->text());

    // What can be told here is told at once, under its field; the server checks it all again.
    if (!plexus::validAlias(alias)) return showAddError(0, errorText(QStringLiteral("ALIAS_INVALID")));
    if (linkNamed(alias)) return showAddError(0, errorText(QStringLiteral("ALIAS_TAKEN")));
    if (!plexus::plausibleAddress(address)) return showAddError(1, errorText(QStringLiteral("ADDRESS_INVALID")));
    if (fingerprint.isEmpty()) return showAddError(2, errorText(QStringLiteral("FINGERPRINT_INVALID")));
    if (fingerprint == plexus::fingerprintWire(ownFingerprint_)) return showAddError(2, errorText(QStringLiteral("OWN_SERVER")));
    for (const Link& link : std::as_const(links_))
        if (plexus::fingerprintWire(link.fingerprint) == fingerprint) return showAddError(2, errorText(QStringLiteral("ALREADY_LINKED")));
    for (const BlockedServer& server : std::as_const(blocked_))
        if (plexus::fingerprintWire(server.fingerprint) == fingerprint) return showAddError(2, errorText(QStringLiteral("BLOCKED")));

    showAddError(-1, QString());
    adding_ = true;
    addButton_->setEnabled(false);
    emit requestPlexus(MAGIC_PLEXUS_LINK_ADD, QJsonObject{ { "alias", alias }, { "address", address }, { "fingerprint", fingerprint } });
}

// --- Answers -------------------------------------------------------------------------------------------------

void PlexusSection::onFrame(quint32 magic, const QJsonObject& obj) {
    switch (magic) {
        case MAGIC_PLEXUS_LINKS_FETCH_RESPONSE: onList(obj); break;
        case MAGIC_PLEXUS_LINK_ADD_RESPONSE:    onAdded(obj); break;
        case MAGIC_PLEXUS_LINK_REMOVE_RESPONSE:
        case MAGIC_PLEXUS_LINK_PAUSE_RESPONSE:
        case MAGIC_PLEXUS_LINK_APPROVE_RESPONSE:
        case MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE:
        case MAGIC_PLEXUS_USER_BLOCK_RESPONSE: onActionAnswered(magic, obj); break;
        case MAGIC_PLEXUS_LINKS_CHANGED:
            // Asked for at once while shown; otherwise once it is.
            if (isVisible()) fetch();
            else stale_ = true;
            break;
        default: break;
    }
}

void PlexusSection::onList(const QJsonObject& obj) {
    fetching_ = false;
    if (!allowed_) return;

    if (obj.value("status").toString().toLower() != QLatin1String("success")) {
        lastFetchError_ = obj.value("error").toString(QStringLiteral("SERVER_ERROR"));
        refresh();
    } else {
        lastFetchError_.clear();
        loaded_ = true;
        ownFingerprint_ = plexus::fingerprintWire(obj.value("ownFingerprint").toString());
        maxLinks_ = std::clamp(obj.value("max").toInt(), 0, kLinksShown);

        // Every text as the server sent it is someone's typing or the network's: cleaned, never markup.
        links_.clear();
        const QJsonArray links = obj.value("links").toArray();
        for (const QJsonValue& value : links) {
            if (links_.size() >= kLinksShown) break;
            const QJsonObject o = value.toObject();

            Link link;
            link.alias = clean(o.value("alias").toString(), plexus::kAliasMaxLength);
            if (link.alias.isEmpty()) continue;
            link.address = clean(o.value("address").toString(), plexus::kAddressMaxLength);
            link.fingerprint = o.value("fingerprint").toString();
            link.pendingFingerprint = o.value("pendingFingerprint").toString();
            link.lastError = clean(o.value("lastError").toString(), kErrorMax);
            for (const QJsonValue& f : o.value("features").toArray()) {
                const QString feature = clean(f.toString(), kFeatureMax);
                if (!feature.isEmpty() && link.features.size() < kFeaturesMax) link.features.append(feature);
            }
            link.sinceMs = msFrom(o.value("since"));
            link.queued = std::max<qint64>(0, static_cast<qint64>(o.value("queued").toDouble()));

            // The oldest item's time; an age instead, when it is too small to be a time.
            const qint64 oldest = static_cast<qint64>(o.value("oldestQueuedMs").toDouble());
            link.oldestQueuedMs = oldest <= 0 ? 0 : oldest < 100000000000LL ? QDateTime::currentMSecsSinceEpoch() - oldest : oldest;

            // Blocked and a changed key say the most; then paused, by hand or by the limits; then the connection.
            link.state = stateNamed(o.value("state").toString());
            link.autoPaused = o.value("autoPaused").toBool();
            if (link.state != State::Blocked && link.state != State::KeyChanged && (o.value("paused").toBool() || link.autoPaused))
                link.state = State::Paused;
            links_.append(link);
        }

        blocked_.clear();
        const QJsonArray blocked = obj.value("blockedServers").toArray();
        for (const QJsonValue& value : blocked) {
            if (blocked_.size() >= kLinksShown) break;
            const QJsonObject o = value.toObject();
            BlockedServer server;
            server.fingerprint = o.value("fingerprint").toString();
            if (plexus::fingerprintHex(server.fingerprint).isEmpty()) continue;
            server.alias = clean(o.value("alias").toString(), plexus::kAliasMaxLength);
            server.sinceMs = msFrom(o.value("since"));
            blocked_.append(server);
        }

        // The remote users this server's operator blocked (17g-3b): every text the server's, cleaned.
        blockedUsers_.clear();
        const QJsonArray users = obj.value("blockedUsers").toArray();
        for (const QJsonValue& value : users) {
            if (blockedUsers_.size() >= kLinksShown * 4) break;
            const QJsonObject o = value.toObject();
            BlockedUser user;
            user.fingerprint = o.value("fingerprint").toString();
            user.userId = o.value("userId").toString();
            if (plexus::fingerprintHex(user.fingerprint).isEmpty() || !synapsys::network::peer::isUserId(user.userId)) continue;
            user.alias = clean(o.value("alias").toString(), plexus::kAliasMaxLength);
            user.name = clean(o.value("name").toString(), 32);
            user.sinceMs = msFrom(o.value("since"));
            blockedUsers_.append(user);
        }

        // Asked about meanwhile and not seen yet: the answer comes on its own, as every answer does.
        refresh();
    }

    if (fetchAgain_) {
        fetchAgain_ = false;
        fetch();
    }
}

void PlexusSection::onAdded(const QJsonObject& obj) {
    adding_ = false;
    addButton_->setEnabled(true);

    if (obj.value("status").toString().toLower() == QLatin1String("success")) {
        name_->clear();
        address_->clear();
        fingerprint_->clear();
        showAddError(-1, QString());
        fetch();
        return;
    }

    // Under the field it is about, or under the form.
    const QString code = obj.value("error").toString(QStringLiteral("SERVER_ERROR"));
    int field = -1;
    if (code == QLatin1String("ALIAS_TAKEN") || code == QLatin1String("ALIAS_INVALID")) field = 0;
    else if (code == QLatin1String("ADDRESS_INVALID")) field = 1;
    else if (code == QLatin1String("FINGERPRINT_INVALID") || code == QLatin1String("OWN_SERVER")
             || code == QLatin1String("ALREADY_LINKED") || code == QLatin1String("BLOCKED")) field = 2;
    showAddError(field, errorText(code));
}

void PlexusSection::onActionAnswered(quint32 magic, const QJsonObject& obj) {
    // A remote user blocked from the pop-up, or unblocked from a row (17g-3b).
    if (magic == MAGIC_PLEXUS_USER_BLOCK_RESPONSE) {
        const bool ok = obj.value("status").toString().toLower() == QLatin1String("success");
        const QString code = obj.value("error").toString(QStringLiteral("SERVER_ERROR"));
        const QString fingerprint = plexus::fingerprintWire(obj.value("fingerprint").toString());

        // Its row's Unblock back. A refusal names no person (and maybe no server): every row of that server, or all.
        if (ok) {
            busyUsers_.remove(fingerprint + QLatin1Char('/') + obj.value("userId").toString());
        } else if (fingerprint.isEmpty()) {
            busyUsers_.clear();
        } else {
            for (auto it = busyUsers_.begin(); it != busyUsers_.end();)
                it = it->startsWith(fingerprint + QLatin1Char('/')) ? busyUsers_.erase(it) : std::next(it);
        }

        // The pop-up's answer: the one while it waits, unless the answer says it is an unblock. The server leaves
        // `blocked` out of the refusals it makes before reading the frame (NOT_CONNECTED, NO_PERMISSION, …).
        auto* dialog = qobject_cast<PlexusUserBlockDialog*>(userBlockDialog_.data());
        const bool forDialog = blockPending_ && dialog && (!obj.contains("blocked") || obj.value("blocked").toBool());
        if (forDialog) {
            blockPending_ = false;
            if (ok) dialog->accept();
            else dialog->showError(userBlockErrorText(code, dialog->alias()));
        } else if (!ok) {
            synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.plexusFailed.title"), userBlockErrorText(code, QString()));
        }
        fetch();
        refresh();
        return;
    }

    if (magic == MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE) busyBlocked_.remove(plexus::fingerprintWire(obj.value("fingerprint").toString()));
    else busy_.remove(obj.value("alias").toString());

    if (obj.value("status").toString().toLower() != QLatin1String("success")) {
        const QString code = obj.value("error").toString(QStringLiteral("SERVER_ERROR"));
        synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.plexusFailed.title"), errorText(code));
    }

    // The buttons come back with the list as it is now; the change itself is told to everyone with LINKS_CHANGED.
    fetch();
    refresh();
}

QString PlexusSection::errorText(const QString& code) const {
    if (code == QLatin1String("NO_PERMISSION"))        return tr("error.plexusNoPermission");
    if (code == QLatin1String("ALIAS_TAKEN"))          return tr("error.plexusAliasTaken");
    if (code == QLatin1String("ALIAS_INVALID"))        return tr("error.plexusAliasInvalid");
    if (code == QLatin1String("ADDRESS_INVALID"))      return tr("error.plexusAddressInvalid");
    if (code == QLatin1String("FINGERPRINT_INVALID"))  return tr("error.plexusFingerprintInvalid");
    if (code == QLatin1String("OWN_SERVER"))           return tr("error.plexusOwnServer");
    if (code == QLatin1String("ALREADY_LINKED"))       return tr("error.plexusAlreadyLinked");
    if (code == QLatin1String("TOO_MANY_LINKS"))       return tr("error.plexusTooManyLinks").arg(maxLinks_);
    if (code == QLatin1String("BLOCKED"))              return tr("error.plexusBlocked");
    if (code == QLatin1String("NOT_FOUND"))            return tr("error.plexusNotFound");
    if (code == QLatin1String("NOT_KEY_CHANGED"))      return tr("error.plexusNotKeyChanged");
    if (code == QLatin1String("FINGERPRINT_MISMATCH")) return tr("error.plexusFingerprintMismatch");
    if (code == QLatin1String("RATE_LIMITED"))         return tr("error.plexusRateLimited");
    return tr("error.plexusServerError");
}

QString PlexusSection::userBlockErrorText(const QString& code, const QString& alias) const {
    // One call each: a link's name holding "%2" stays a name.
    const QString server = alias.isEmpty() ? tr("label.plexusThatServer") : alias;
    if (code == QLatin1String("NAME_UNKNOWN"))   return tr("error.plexusNameUnknown").arg(server);
    if (code == QLatin1String("NAME_AMBIGUOUS")) return tr("error.plexusNameAmbiguous").arg(server);
    if (code == QLatin1String("NOT_FOUND"))      return tr("error.plexusUserBlockNoServer").arg(server);
    if (code == QLatin1String("TOO_MANY"))       return tr("error.plexusUserBlockTooMany");
    if (code == QLatin1String("INVALID_FORMAT")) return tr("error.plexusUserBlockFormat");
    return errorText(code);
}

void PlexusSection::setHomeName(const QString& home) {
    if (home_ == home) return;
    home_ = home;
    ownName_->setFullText(home_);
    ownName_->setToolTip(synapsys::ui::plainToolTip(home_));
    ownName_->setVisible(!home_.isEmpty());
    usersNote_->setText(tr("label.plexusUsersNote").arg(home_.isEmpty() ? tr("label.plexusThisServer") : home_));
}

QString PlexusSection::blockedUserShown(const BlockedUser& user) {
    const QString who = user.name.isEmpty() ? QLatin1Char('#') + user.userId : user.name;
    return user.alias.isEmpty() ? who : who + QLatin1Char('@') + user.alias;
}

void PlexusSection::openUserBlock() {
    if (userBlockDialog_ || !allowed_) return;

    // The links by name; the person by a name their server sent here, or #id.
    QStringList aliases;
    for (const Link& link : std::as_const(links_)) aliases << link.alias;
    auto* dialog = new PlexusUserBlockDialog(aliases);
    userBlockDialog_ = dialog;
    blockPending_ = false;
    connect(dialog, &PlexusUserBlockDialog::submitted, this, [this](const QJsonObject& body) {
        blockPending_ = true;
        emit requestPlexus(MAGIC_PLEXUS_USER_BLOCK, body);
    });
    connect(dialog, &QDialog::finished, this, [this] { blockPending_ = false; });

    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void PlexusSection::showAddError(int field, const QString& text) {
    QLabel* const errors[] = { nameError_, addressError_, fingerprintError_ };
    for (QLabel* error : errors) error->hide();
    formError_->hide();
    if (text.isEmpty()) return;

    QLabel* shown = field >= 0 && field < 3 ? errors[field] : formError_;
    shown->setText(text);
    shown->show();

    QLineEdit* const fields[] = { name_, address_, fingerprint_ };
    if (field >= 0 && field < 3) fields[field]->setFocus();
}

void PlexusSection::onConnectionEnded() {
    // What was asked gets no answer: everything is let go, and the list asked for again once back.
    fetching_ = false;
    fetchAgain_ = false;
    adding_ = false;
    addButton_->setEnabled(true);
    busy_.clear();
    busyBlocked_.clear();
    busyUsers_.clear();
    blockPending_ = false;
    stale_ = true;
    if (auto* dialog = qobject_cast<PlexusUserBlockDialog*>(userBlockDialog_.data())) dialog->showError(errorText(QStringLiteral("NOT_CONNECTED")));
    refresh();
}

// --- The list --------------------------------------------------------------------------------------------------

QString PlexusSection::countText() const {
    if (!loaded_ || !allowed_) return {};
    return tr("label.plexusCount").arg(QString::number(links_.size()), QString::number(maxLinks_));
}

const PlexusSection::Link* PlexusSection::linkNamed(const QString& alias) const {
    for (const Link& link : links_)
        if (link.alias == alias) return &link;
    return nullptr;
}

bool PlexusSection::keyPending(const Link& link) {
    return (link.state == State::KeyChanged || link.state == State::Up) && !plexus::fingerprintHex(link.pendingFingerprint).isEmpty();
}

QString PlexusSection::stateTone(const Link& link) {
    switch (link.state) {
        case State::Up:          return keyPending(link) ? QStringLiteral("warn") : QStringLiteral("ok");
        case State::Unreachable: return QStringLiteral("warn");
        case State::KeyChanged:
        case State::Blocked:     return QStringLiteral("danger");
        case State::Paused:      return link.autoPaused ? QStringLiteral("warn") : QStringLiteral("muted");
        case State::Connecting:
        case State::Waiting:     return QStringLiteral("muted");
    }
    return QStringLiteral("muted");
}

QString PlexusSection::stateText(const Link& link) const {
    switch (link.state) {
        case State::Up:         return keyPending(link) ? tr("label.plexusStateUpKeyPending") : tr("label.plexusStateUp");
        case State::Connecting: return tr("label.plexusStateConnecting");
        case State::KeyChanged: return tr("label.plexusStateKeyChanged");
        case State::Paused:     return link.autoPaused ? tr("label.plexusStateAutoPaused") : tr("label.plexusStatePaused");
        case State::Blocked:    return tr("label.plexusStateBlocked");
        case State::Waiting:    return tr("label.plexusStateWaiting");
        case State::Unreachable: break;
    }

    // Since a time today, or since a day before; the last error is the network's words, put in as they are.
    QString since;
    if (link.sinceMs > 0) {
        const QDateTime when = QDateTime::fromMSecsSinceEpoch(link.sinceMs).toLocalTime();
        const DateTimeFormat& format = DateTimeFormat::instance();
        since = when.date() == QDate::currentDate() ? format.formatTime(when.time()) : format.formatDate(when.date());
    }
    if (since.isEmpty())
        return link.lastError.isEmpty() ? tr("label.plexusStateUnreachable") : tr("label.plexusStateUnreachableError").arg(link.lastError);
    return link.lastError.isEmpty() ? tr("label.plexusStateUnreachableSince").arg(since)
                                    : tr("label.plexusStateUnreachableSinceError").arg(since, link.lastError);
}

QString PlexusSection::ageText(qint64 ms) const {
    const qint64 seconds = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - ms) / 1000);
    if (seconds < 60) return tr("label.plexusAgeNow");
    if (seconds < 3600) return tr("label.plexusAgeMinutes").arg(seconds / 60);
    if (seconds < 86400) return tr("label.plexusAgeHours").arg(seconds / 3600);
    const qint64 days = seconds / 86400;
    return days == 1 ? tr("label.plexusAgeDay") : tr("label.plexusAgeDays").arg(days);
}

PlexusSection::Row PlexusSection::makeRow(const Link& link) {
    Row row;
    row.widget = new QWidget(table_);
    row.widget->setObjectName("plexusRow");
    row.widget->setAttribute(Qt::WA_StyledBackground, true);
    row.widget->setMinimumHeight(kRowHeight);
    row.widget->setProperty("alias", link.alias);
    row.grid = new QGridLayout(row.widget);
    row.grid->setContentsMargins(kRowPadX - 1, kRowPadY, kRowPadX - 1, kRowPadY);
    row.grid->setHorizontalSpacing(kColumnGap);
    row.grid->setVerticalSpacing(4);

    // The server: its letter on its color, its name over its address. Both are the server's text, cut short to fit.
    row.server = new QWidget(row.widget);
    auto* serverRow = new QHBoxLayout(row.server);
    serverRow->setContentsMargins(0, 0, 0, 0);
    serverRow->setSpacing(8);
    serverRow->addWidget(new LetterBadge(link.alias, row.server), 0, Qt::AlignVCenter);
    auto* names = new QVBoxLayout;
    names->setContentsMargins(0, 0, 0, 0);
    names->setSpacing(0);
    row.name = new ElidedLabel(row.server);
    row.name->setObjectName("plexusName");
    row.name->setFullText(link.alias);
    row.name->setToolTip(synapsys::ui::plainToolTip(link.alias));
    row.host = new ElidedLabel(row.server);
    row.host->setObjectName("plexusHost");
    row.host->setFullText(link.address);
    row.host->setToolTip(synapsys::ui::plainToolTip(link.address));
    names->addWidget(row.name);
    names->addWidget(row.host);
    serverRow->addLayout(names, 1);

    // Its fingerprint, short; while a new key waits, the new one's, marked.
    const bool keyChanged = keyPending(link);
    const QString shownFingerprint = keyChanged
        ? tr("label.plexusNewKey").arg(plexus::fingerprintShown(link.pendingFingerprint, kShortGroups - 1))
        : plexus::fingerprintShown(link.fingerprint, kShortGroups);
    row.fingerprint = label(shownFingerprint, "plexusFingerprint", row.widget);
    row.fingerprint->setFont(monospace(Text::FinePrint));
    row.fingerprint->setProperty("keyChanged", keyChanged);
    row.fingerprint->setToolTip(synapsys::ui::plainToolTip(
        plexus::fingerprintShown(keyChanged ? link.pendingFingerprint : link.fingerprint)));

    row.features = label(link.features.isEmpty() ? QStringLiteral("—") : link.features.join(QStringLiteral(" · ")),
                         "plexusFeatures", row.widget);
    row.features->setWordWrap(true);

    // The state: its dot, level with the first line of its words, in its color.
    row.state = new QWidget(row.widget);
    auto* stateRow = new QHBoxLayout(row.state);
    stateRow->setContentsMargins(0, 0, 0, 0);
    stateRow->setSpacing(6);
    row.stateText = label(stateText(link), "plexusState", row.state);
    row.stateText->setWordWrap(true);
    row.stateText->setProperty("tone", stateTone(link));
    row.stateText->ensurePolished();
    auto* dot = new QWidget(row.state);
    dot->setObjectName("plexusDot");
    dot->setAttribute(Qt::WA_StyledBackground, true);
    dot->setFixedSize(kDot, kDot);
    dot->setProperty("tone", stateTone(link));
    auto* dotBox = new QVBoxLayout;
    // Centered on the capitals of the first line, not on the line's full height, which leaves room above them.
    const QFontMetrics metrics = row.stateText->fontMetrics();
    const int capsMiddle = row.stateText->contentsMargins().top() + metrics.ascent() - qRound(metrics.capHeight() / 2.0);
    dotBox->setContentsMargins(0, std::max(0, capsMiddle - kDot / 2), 0, 0);
    dotBox->addWidget(dot);
    dotBox->addStretch(1);
    stateRow->addLayout(dotBox);
    stateRow->addWidget(row.stateText, 1, Qt::AlignTop);

    // What waits to go to it: held while it cannot go, how many and how old otherwise.
    const bool held = link.state == State::KeyChanged || link.state == State::Paused || link.state == State::Blocked;
    if (link.queued == 0) row.queuedWide = QStringLiteral("0");
    else if (held) row.queuedWide = tr("label.plexusQueuedHeld").arg(link.queued);
    else if (link.oldestQueuedMs > 0) row.queuedWide = tr("label.plexusQueuedAge").arg(QString::number(link.queued), ageText(link.oldestQueuedMs));
    else row.queuedWide = QString::number(link.queued);
    row.queuedNarrow = tr("label.plexusQueuedNarrow").arg(row.queuedWide);
    row.queued = label(row.queuedWide, "plexusQueued", row.widget);
    row.queued->setWordWrap(true);

    // Pause or Resume, Compare key while a new key waits, and Remove.
    row.actions = new QWidget(row.widget);
    auto* buttons = new QHBoxLayout(row.actions);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(4);
    buttons->addStretch(1);
    const QString alias = link.alias;
    const bool busy = busy_.contains(alias);
    if (link.state == State::KeyChanged || keyChanged) {
        QPushButton* compare = rowButton(tr("button.plexusCompareKey"), "plexusAction", row.actions);
        compare->setProperty("danger", true);
        compare->setEnabled(!busy && keyChanged);
        connect(compare, &QPushButton::clicked, this, [this, alias] { compareKey(alias); });
        buttons->addWidget(compare);
    } else if (link.state != State::Blocked) {
        const bool paused = link.state == State::Paused;
        QPushButton* pause = rowButton(paused ? tr("button.plexusResume") : tr("button.plexusPause"), "plexusAction", row.actions);
        pause->setEnabled(!busy);
        connect(pause, &QPushButton::clicked, this, [this, alias, paused] {
            sendFor(MAGIC_PLEXUS_LINK_PAUSE, QJsonObject{ { "alias", alias }, { "paused", !paused } });
        });
        buttons->addWidget(pause);
    }

    // Block, or Unblock while blocked (17h-fix): the link stays, carrying nothing, until unblocked.
    const QString wire = plexus::fingerprintWire(link.fingerprint);
    if (!wire.isEmpty()) {
        const bool blocked = link.state == State::Blocked;
        QPushButton* block = rowButton(blocked ? tr("button.plexusUnblock") : tr("button.plexusBlockLink"), "plexusAction", row.actions);
        block->setEnabled(!busy && !busyBlocked_.contains(wire));
        connect(block, &QPushButton::clicked, this, [this, alias, wire, blocked] {
            if (blocked) sendServerBlock(wire, false);
            else openServerBlock(alias);
        });
        buttons->addWidget(block);
    }

    QPushButton* remove = rowButton(tr("button.plexusRemove"), "plexusRemove", row.actions);
    remove->setEnabled(!busy);
    connect(remove, &QPushButton::clicked, this, [this, alias] { confirmRemove(alias); });
    buttons->addWidget(remove);
    return row;
}

void PlexusSection::rebuildRows() {
    // The old rows go once control is back: one of their buttons may be what led here.
    for (Row& row : rows_) {
        rowsLayout_->removeWidget(row.widget);
        row.widget->hide();
        row.widget->deleteLater();
    }
    rows_.clear();

    for (int i = 0; i < links_.size(); ++i) {
        Row row = makeRow(links_.at(i));
        row.widget->setProperty("first", i == 0);
        rowsLayout_->addWidget(row.widget);
        rows_.append(row);
    }
}

void PlexusSection::refresh() {
    rebuildRows();

    // No rows: there are none yet, the list has not come, or it was refused.
    empty_->setVisible(rows_.isEmpty());
    if (!lastFetchError_.isEmpty()) empty_->setText(errorText(lastFetchError_));
    else empty_->setText(loaded_ ? tr("label.plexusEmpty") : tr("label.plexusLoading"));

    // This server's fingerprint whole, in two lines of eight groups, once the server said it.
    const QStringList groups = plexus::fingerprintGroups(ownFingerprint_);
    ownFingerprintText_->setText(groups.isEmpty() ? plexus::fingerprintShown(ownFingerprint_)
                                                  : groups.mid(0, kOwnGroups).join(QLatin1Char(' ')) + QLatin1Char('\n')
                                                        + groups.mid(kOwnGroups).join(QLatin1Char(' ')));
    ownCard_->setVisible(!ownFingerprint_.isEmpty());

    // The blocked servers, each with Unblock; "None" while there are none.
    while (QLayoutItem* item = blockedList_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    blockedHeading_->setText(tr("label.plexusBlockedHeading").arg(blocked_.size()).toUpper());
    if (blocked_.isEmpty()) blockedList_->addWidget(label(tr("label.plexusNone"), "plexusPanelText", blockedPanel_));
    for (const BlockedServer& server : std::as_const(blocked_)) {
        auto* line = new QWidget(blockedPanel_);
        auto* h = new QHBoxLayout(line);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);

        auto* name = new ElidedLabel(line);
        name->setObjectName("plexusPanelText");
        name->setFullText(server.alias.isEmpty() ? plexus::fingerprintShown(server.fingerprint, kShortGroups) : server.alias);
        name->setToolTip(synapsys::ui::plainToolTip(plexus::fingerprintShown(server.fingerprint)));
        h->addWidget(name, 1);
        if (!server.alias.isEmpty()) {
            QLabel* fp = label(plexus::fingerprintShown(server.fingerprint, kShortGroups), "plexusPanelFingerprint", line);
            fp->setFont(monospace(Text::FinePrint));
            h->addWidget(fp);
        }

        const QString wire = plexus::fingerprintWire(server.fingerprint);
        QPushButton* unblock = rowButton(tr("button.plexusUnblock"), "plexusAction", line);
        unblock->setEnabled(!busyBlocked_.contains(wire));
        connect(unblock, &QPushButton::clicked, this, [this, wire, unblock] {
            unblock->setEnabled(false);
            sendServerBlock(wire, false);
        });
        h->addWidget(unblock);
        blockedList_->addWidget(line);
    }

    // The blocked remote users, each with Unblock; "None" while there are none (17g-3b).
    while (QLayoutItem* item = usersList_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    usersHeading_->setText(tr("label.plexusUsersHeading").arg(blockedUsers_.size()).toUpper());
    userBlock_->setEnabled(loaded_ && !links_.isEmpty());
    serverBlock_->setEnabled(loaded_);
    if (blockedUsers_.isEmpty()) usersList_->addWidget(label(tr("label.plexusNone"), "plexusPanelText", usersPanel_));
    for (const BlockedUser& user : std::as_const(blockedUsers_)) {
        auto* line = new QWidget(usersPanel_);
        auto* h = new QHBoxLayout(line);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);

        auto* name = new ElidedLabel(line);
        name->setObjectName("plexusPanelText");
        name->setFullText(blockedUserShown(user));
        name->setToolTip(synapsys::ui::plainToolTip(blockedUserShown(user) + QLatin1Char('\n') + plexus::fingerprintShown(user.fingerprint)));
        h->addWidget(name, 1);

        const QString wire = plexus::fingerprintWire(user.fingerprint);
        const QString busyKey = wire + QLatin1Char('/') + user.userId;
        QPushButton* unblock = rowButton(tr("button.plexusUnblock"), "plexusAction", line);
        unblock->setEnabled(!busyUsers_.contains(busyKey));
        const QString userId = user.userId;
        connect(unblock, &QPushButton::clicked, this, [this, wire, userId, busyKey, unblock] {
            busyUsers_.insert(busyKey);
            unblock->setEnabled(false);
            emit requestPlexus(MAGIC_PLEXUS_USER_BLOCK, QJsonObject{ { "fingerprint", wire }, { "userId", userId }, { "blocked", false } });
        });
        h->addWidget(unblock);
        usersList_->addWidget(line);
    }

    // A pop-up about a link that is gone, or whose new key is not the one it shows, closes.
    if (auto* dialog = qobject_cast<PlexusKeyDialog*>(keyDialog_.data())) {
        const Link* link = linkNamed(dialog->alias());
        if (!link || !keyPending(*link)
            || plexus::fingerprintWire(link->pendingFingerprint) != plexus::fingerprintWire(dialog->presented()))
            dialog->reject();
    }
    if (auto* dialog = qobject_cast<PlexusRemoveDialog*>(removeDialog_.data()); dialog && !linkNamed(dialog->alias()))
        dialog->reject();

    fitToWidth();
    emit countChanged(countText());
}

// --- Pop-ups ---------------------------------------------------------------------------------------------------

void PlexusSection::compareKey(const QString& alias) {
    const Link* link = linkNamed(alias);
    if (!link || !keyPending(*link) || keyDialog_) return;

    auto* dialog = new PlexusKeyDialog(alias, link->fingerprint, link->pendingFingerprint);
    keyDialog_ = dialog;

    // Sent only while the link still waits for that same key: the server checks it once more too. Approving
    // pins the new key; keeping sends the pinned one, which drops the new one.
    connect(dialog, &QDialog::finished, this, [this, dialog](int result) {
        if (result != QDialog::Accepted && result != PlexusKeyDialog::KeepPinned) return;
        const Link* now = linkNamed(dialog->alias());
        const QString presented = plexus::fingerprintWire(dialog->presented());
        if (!now || !keyPending(*now) || plexus::fingerprintWire(now->pendingFingerprint) != presented) return;
        const QString chosen = result == QDialog::Accepted ? presented : plexus::fingerprintWire(now->fingerprint);
        sendFor(MAGIC_PLEXUS_LINK_APPROVE, QJsonObject{ { "alias", dialog->alias() }, { "fingerprint", chosen } });
    });

    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void PlexusSection::confirmRemove(const QString& alias) {
    const Link* link = linkNamed(alias);
    if (!link || removeDialog_) return;

    auto* dialog = new PlexusRemoveDialog(alias, link->queued);
    removeDialog_ = dialog;
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        if (linkNamed(dialog->alias())) sendFor(MAGIC_PLEXUS_LINK_REMOVE, QJsonObject{ { "alias", dialog->alias() } });
    });

    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void PlexusSection::sendServerBlock(const QString& fingerprint, bool blocked) {
    if (fingerprint.isEmpty() || busyBlocked_.contains(fingerprint)) return;
    busyBlocked_.insert(fingerprint);
    emit requestPlexus(MAGIC_PLEXUS_SERVER_BLOCK, QJsonObject{ { "fingerprint", fingerprint }, { "blocked", blocked } });
    refresh();
}

void PlexusSection::openServerBlock(const QString& alias) {
    if (serverBlockDialog_ || !allowed_ || !loaded_) return;
    const Link* link = alias.isEmpty() ? nullptr : linkNamed(alias);
    if (!alias.isEmpty() && (!link || link->state == State::Blocked)) return;

    // What cannot be blocked from here: this server, and the servers blocked already.
    QStringList refused{ plexus::fingerprintWire(ownFingerprint_) };
    for (const BlockedServer& server : std::as_const(blocked_)) refused << plexus::fingerprintWire(server.fingerprint);

    auto* dialog = new PlexusServerBlockDialog(alias, link ? link->fingerprint : QString(), refused);
    serverBlockDialog_ = dialog;
    connect(dialog, &QDialog::accepted, this, [this, dialog] { sendServerBlock(dialog->fingerprint(), true); });

    synapsys::ui::OverlayOptions options;
    options.heading = false;
    synapsys::ui::Overlay::open(dialog, this, options);
}

void PlexusSection::copyOwnFingerprint() {
    if (ownFingerprint_.isEmpty()) return;
    QApplication::clipboard()->setText(ownFingerprint_);
    copy_->setText(tr("button.plexusCopied"));
    QTimer::singleShot(kCopiedMs, copy_, [this] { copy_->setText(tr("button.plexusCopy")); });
}
