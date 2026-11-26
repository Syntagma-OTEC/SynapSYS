#include "PostDialog.h"

#include "src/ui/base/Icons.h"
#include "src/ui/base/widgets/Chip.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/widgets/ToggleSwitch.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QDateEdit>
#include <QFrame>
#include <QMenu>
#include <QComboBox>
#include <QRegularExpressionValidator>
#include <QTimeZone>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QToolButton>
#include <QVBoxLayout>

namespace p = synapsys::model::posts;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("PostDialog", key); }

    /** @brief The longest body that fits a message once sealed, with the title beside it. */
    constexpr int kMaxBodyChars = 6000;

    /** @brief A layout's picture, in the theme's colour for @p role. */
    QPixmap layoutPicture(const QString& svg, const QString& role, qreal ratio) {
        const QSize size(48, 36);
        QPixmap pm(size * ratio);
        pm.fill(Qt::transparent);

        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            QSvgRenderer(svg).render(&p, QRectF(QPointF(0, 0), QSizeF(size) * ratio));

            // The files ship their own grey; painted over so they follow the theme.
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(pm.rect(), synapsys::theme::ThemeColors::instance().color(role));
        }
        pm.setDevicePixelRatio(ratio);
        return pm;
    }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }
}

PostDialog::PostDialog(const QString& title, const QString& body, bool hasCover, bool editing, p::Layout layout,
                       const Publishing& publishing, QWidget* parent)
    : QDialog(parent), hadCover_(hasCover), editing_(editing), publishing_(publishing), also_(publishing.also) {
    setObjectName(QStringLiteral("postDialog"));
    setWindowTitle(editing ? text("dialog.editPost.title") : text("dialog.newPost.title"));
    setMinimumSize(560, 480);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);

    root->addWidget(sectionLabel(text("label.postTitle"), this));
    title_ = new QLineEdit(title, this);
    title_->setMaxLength(p::kMaxTitleChars);
    title_->setPlaceholderText(text("placeholder.postTitle"));
    root->addWidget(title_);

    root->addWidget(sectionLabel(text("label.postBody"), this));
    body_ = new QPlainTextEdit(body, this);
    body_->setPlaceholderText(text("placeholder.postBody"));

    connect(body_, &QPlainTextEdit::textChanged, this, [this] {
        const QString words = body_->toPlainText();
        if (words.size() > kMaxBodyChars) {
            const QSignalBlocker hold(body_);
            body_->setPlainText(words.left(kMaxBodyChars));
            body_->moveCursor(QTextCursor::End);
        }

        refresh();
    });

    root->addWidget(body_, 1);

    // A picture at the top, under the title; a post being changed keeps the one it has, or loses it.
    root->addWidget(sectionLabel(text("label.postCover"), this));
    auto* coverRow = new QHBoxLayout;

    cover_ = new QLabel(this);
    cover_->setObjectName(QStringLiteral("createChannelWhere"));
    cover_->setTextFormat(Qt::PlainText);

    pickCover_ = new QPushButton(text("button.pickCover"), this);
    pickCover_->setProperty("class", QStringLiteral("link"));
    pickCover_->setCursor(Qt::PointingHandCursor);
    pickCover_->setVisible(!editing);

    dropCover_ = new QPushButton(text("button.dropCover"), this);
    dropCover_->setProperty("class", QStringLiteral("link"));
    dropCover_->setCursor(Qt::PointingHandCursor);

    coverRow->addWidget(cover_, 1);
    coverRow->addWidget(pickCover_);
    coverRow->addWidget(dropCover_);
    root->addLayout(coverRow);

    connect(pickCover_, &QPushButton::clicked, this, [this] {
        QSettings settings;
        const QString start = settings.value(QStringLiteral("composer/attachDir"),
                                             QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
        const QString path = QFileDialog::getOpenFileName(this, text("dialog.pickCover.title"), start,
            QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter")
                + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif)"));

        if (path.isEmpty()) return;

        settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(path).absolutePath());
        coverPath_ = path;
        showCover();
    });

    connect(dropCover_, &QPushButton::clicked, this, [this] {
        coverPath_.clear();
        if (hadCover_) coverRemoved_ = true;
        showCover();
    });

    // Where the cover goes against the words: four pictures of a card to pick from.
    root->addWidget(sectionLabel(text("label.postLayout"), this));
    auto* layoutRow = new QHBoxLayout;
    layoutRow->setSpacing(8);
    layouts_ = new QButtonGroup(this);
    layouts_->setExclusive(true);

    struct Choice { p::Layout layout; const char* svg; const char* words; };
    const Choice choices[] = {
        { p::Layout::Banner,     ":/icons/assets/icons/post-layout-banner.svg", "button.layoutBanner" },
        { p::Layout::ImageRight, ":/icons/assets/icons/post-layout-right.svg",  "button.layoutRight" },
        { p::Layout::ImageLeft,  ":/icons/assets/icons/post-layout-left.svg",   "button.layoutLeft" },
        { p::Layout::ImageLast,  ":/icons/assets/icons/post-layout-last.svg",   "button.layoutLast" },
    };

    const qreal ratio = devicePixelRatioF();
    for (const Choice& c : choices) {
        auto* button = new QToolButton(this);
        button->setObjectName(QStringLiteral("postLayoutButton"));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setText(text(c.words));

        QIcon icon;
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-muted"), ratio), QIcon::Normal, QIcon::Off);
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-bright"), ratio), QIcon::Normal, QIcon::On);
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-disabled"), ratio), QIcon::Disabled, QIcon::Off);
        icon.addPixmap(layoutPicture(QString::fromLatin1(c.svg), QStringLiteral("text-disabled"), ratio), QIcon::Disabled, QIcon::On);

        button->setIcon(icon);
        button->setIconSize(QSize(48, 36));
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        layouts_->addButton(button, static_cast<int>(c.layout));
        layoutRow->addWidget(button);
    }

    if (QAbstractButton* chosen = layouts_->button(static_cast<int>(layout))) chosen->setChecked(true);
    else layouts_->button(static_cast<int>(p::Layout::Banner))->setChecked(true);

    root->addLayout(layoutRow);
    if (publishing_.offered) addPublishing(root);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    post_ = buttons->addButton(editing ? text("button.savePost") : text("button.publishPost"), QDialogButtonBox::AcceptRole);
    post_->setDefault(true);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(title_, &QLineEdit::textChanged, this, &PostDialog::refresh);

    root->addWidget(buttons);

    showCover();
    refresh();
    title_->setFocus();
}

QString PostDialog::title() const {
    return title_->text().simplified().left(p::kMaxTitleChars);
}

QString PostDialog::body() const {
    return body_->toPlainText().trimmed().left(kMaxBodyChars);
}

p::Layout PostDialog::layout() const {
    const int id = layouts_->checkedId();
    return id < 0 ? p::Layout::Banner : static_cast<p::Layout>(id);
}

void PostDialog::refresh() {
    if (!post_) return;

    // Later: a time a minute ahead at the soonest and a year at the latest, said in the button and under the time.
    QString problem;
    const bool later = later_ && later_->isChecked();
    if (later) {
        const qint64 ahead = publishAt().toMSecsSinceEpoch() - QDateTime::currentMSecsSinceEpoch();
        if (!pickedTime().isValid()) problem = text("label.postBadTime");
        else if (ahead < p::kMinScheduleAheadMs) problem = text("label.postTooSoon");
        else if (ahead > p::kMaxScheduleAheadMs) problem = text("label.postTooLate");
    }
    if (problem_) {
        problem_->setText(problem);
        problem_->setVisible(!problem.isEmpty());
    }
    if (zone_ && later) {
        const QDateTime local(date_->date(), pickedTime());
        zone_->setText(text("label.postZone").arg(QString::fromUtf8(QTimeZone::systemTimeZoneId()),
                                                  local.toUTC().toString(QStringLiteral("HH:mm"))));
    }
    if (!editing_) post_->setText(later ? text("button.schedulePost") : text("button.publishPost"));
    post_->setEnabled(!title().isEmpty() && !body().isEmpty() && problem.isEmpty());
}

QDateTime PostDialog::publishAt() const {
    if (!later_ || !later_->isChecked()) return {};
    return QDateTime(date_->date(), pickedTime()).toUTC();
}

QTime PostDialog::pickedTime() const {
    return QTime::fromString(time_->currentText().trimmed(), QStringLiteral("H:mm"));
}

bool PostDialog::asksToConfirm() const {
    return confirm_ && confirm_->isChecked();
}

void PostDialog::addPublishing(QVBoxLayout* root) {
    // Ask readers to confirm: a switch, and what it does in a line under it.
    auto* confirmRow = new QHBoxLayout;
    confirmRow->setSpacing(10);
    auto* words = new QVBoxLayout;
    words->setSpacing(0);
    auto* confirmTitle = new QLabel(text("label.postConfirm"), this);
    confirmTitle->setObjectName(QStringLiteral("postConfirmTitle"));
    auto* confirmNote = new QLabel(text("label.postConfirmNote"), this);
    confirmNote->setObjectName(QStringLiteral("createChannelWhere"));
    confirmNote->setWordWrap(true);
    words->addWidget(confirmTitle);
    words->addWidget(confirmNote);
    confirmRow->addLayout(words, 1);
    auto* toggle = new ToggleSwitch(this);
    toggle->setChecked(publishing_.confirm);
    toggle->setAccessibleName(text("label.postConfirm"));
    confirm_ = toggle;
    confirmRow->addWidget(toggle, 0, Qt::AlignVCenter);
    root->addLayout(confirmRow);

    // Now or later: two halves of one switch, and when, in this device's time zone.
    root->addWidget(sectionLabel(text("label.postPublish"), this));
    auto* segments = new QFrame(this);
    segments->setObjectName(QStringLiteral("postSegments"));
    auto* halves = new QHBoxLayout(segments);
    halves->setContentsMargins(0, 0, 0, 0);
    halves->setSpacing(0);
    auto* group = new QButtonGroup(this);
    now_ = new QPushButton(text("button.postNow"), segments);
    later_ = new QPushButton(text("button.postLater"), segments);
    for (QPushButton* b : { now_, later_ }) {
        b->setObjectName(QStringLiteral("postSegment"));
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        group->addButton(b);
        halves->addWidget(b);
    }
    const bool waiting = publishing_.at.isValid();
    (waiting ? later_ : now_)->setChecked(true);
    now_->setEnabled(!waiting);
    auto* switchRow = new QHBoxLayout;
    switchRow->addWidget(segments);
    switchRow->addStretch(1);
    root->addLayout(switchRow);

    when_ = new QWidget(this);
    when_->setObjectName(QStringLiteral("formBuilderInner"));
    auto* whenRow = new QHBoxLayout(when_);
    whenRow->setContentsMargins(0, 0, 0, 0);
    whenRow->setSpacing(8);
    const QDateTime start = waiting ? publishing_.at.toLocalTime() : QDateTime::currentDateTime().addSecs(3600);
    date_ = new QDateEdit(start.date(), when_);
    date_->setCalendarPopup(true);
    date_->setMinimumDate(QDate::currentDate());
    // The time as the date is: a field with its list, every quarter hour, or any minute typed.
    time_ = new QComboBox(when_);
    time_->setEditable(true);
    time_->setInsertPolicy(QComboBox::NoInsert);
    time_->setMaxVisibleItems(12);
    for (int minutes = 0; minutes < 24 * 60; minutes += 15)
        time_->addItem(QTime(minutes / 60, minutes % 60).toString(QStringLiteral("HH:mm")));
    time_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("([01]?[0-9]|2[0-3]):[0-5][0-9]")), time_));
    time_->setEditText(QTime(start.time().hour(), start.time().minute()).toString(QStringLiteral("HH:mm")));
    time_->setMinimumContentsLength(5);
    time_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    date_->setDisplayFormat(QStringLiteral("ddd d MMM yyyy"));
    zone_ = new QLabel(when_);
    zone_->setObjectName(QStringLiteral("createChannelWhere"));
    zone_->setTextFormat(Qt::PlainText);
    zone_->setWordWrap(true);
    whenRow->addWidget(date_);
    whenRow->addWidget(time_);
    whenRow->addWidget(zone_, 1);
    root->addWidget(when_);
    problem_ = new QLabel(this);
    problem_->setObjectName(QStringLiteral("postProblem"));
    problem_->setTextFormat(Qt::PlainText);
    problem_->hide();
    root->addWidget(problem_);

    connect(later_, &QPushButton::toggled, this, [this](bool on) {
        when_->setVisible(on);
        refresh();
    });
    connect(date_, &QDateEdit::dateChanged, this, &PostDialog::refresh);
    connect(time_, &QComboBox::currentTextChanged, this, &PostDialog::refresh);
    when_->setVisible(later_->isChecked());

    // Also post in: other announcement channels, each its own copy.
    if (publishing_.channels.isEmpty() && also_.isEmpty()) return;
    root->addWidget(sectionLabel(text("label.postAlsoIn"), this));
    auto* chipsHolder = new QWidget(this);
    chipsHolder->setObjectName(QStringLiteral("formBuilderInner"));
    chips_ = new QHBoxLayout(chipsHolder);
    chips_->setContentsMargins(0, 0, 0, 0);
    chips_->setSpacing(6);
    root->addWidget(chipsHolder);
    auto* note = new QLabel(publishing_.channelsFixed ? text("label.postAlsoFixed") : text("label.postAlsoNote"), this);
    note->setObjectName(QStringLiteral("createChannelWhere"));
    note->setWordWrap(true);
    root->addWidget(note);
    showAlso();
}

void PostDialog::showAlso() {
    while (QLayoutItem* item = chips_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    const auto nameOf = [this](quint64 id) {
        for (const auto& [name, channel] : std::as_const(publishing_.channels)) if (channel == id) return name;
        return QString::number(id);
    };
    QWidget* holder = chips_->parentWidget();
    for (quint64 id : std::as_const(also_)) {
        auto* glyph = new QLabel;
        glyph->setPixmap(synapsys::ui::tintedIcon(QStringLiteral(":/icons/assets/icons/channel-types/announcements.svg"), 16,
                                                  synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")), devicePixelRatioF()));
        auto* chip = new synapsys::ui::Chip(nameOf(id), glyph, false, holder);
        if (!publishing_.channelsFixed)
            chip->addRemove(text("tooltip.postAlsoRemove"), this, [this, id] {
                also_.removeAll(id);
                showAlso();
            });
        chips_->addWidget(chip);
    }

    // One more, while there are channels left and room for them.
    QVector<QPair<QString, quint64>> left;
    for (const auto& c : std::as_const(publishing_.channels)) if (!also_.contains(c.second)) left.append(c);
    if (!publishing_.channelsFixed && !left.isEmpty() && also_.size() < p::kMaxAlsoPostIn) {
        auto* add = new QPushButton(text("button.postAlsoAdd"), holder);
        add->setProperty("class", QStringLiteral("link"));
        add->setCursor(Qt::PointingHandCursor);
        connect(add, &QPushButton::clicked, this, [this, add, left] {
            // Heap menu, shown without waiting: it goes with its parent if the dialog is closed under it.
            auto* menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            for (const auto& [name, id] : left)
                connect(menu->addAction(synapsys::ui::literalMnemonic(QStringLiteral("#") + name)), &QAction::triggered, this, [this, id = id] {
                    also_.append(id);
                    showAlso();
                });
            menu->popup(add->mapToGlobal(QPoint(0, add->height())));
        });
        chips_->addWidget(add);
    }
    chips_->addStretch(1);
}

void PostDialog::showCover() {
    if (!coverPath_.isEmpty()) cover_->setText(QFileInfo(coverPath_).fileName());
    else if (hadCover_ && !coverRemoved_) cover_->setText(text("label.coverKept"));
    else cover_->setText(text("label.noCover"));

    const bool covered = !coverPath_.isEmpty() || (hadCover_ && !coverRemoved_);
    dropCover_->setVisible(covered);

    // Without a cover there is nothing to lay out.
    if (layouts_) for (QAbstractButton* b : layouts_->buttons()) b->setEnabled(covered);
}
