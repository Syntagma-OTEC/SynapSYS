/**
 * @file NotifyDialog.cpp
 * @brief Implementation of NotifyDialog.h.
 * @author SashexSRB
 */

#include "NotifyDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/NotifyMenus.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QStyle>
#include <QStyleOptionButton>
#include <QVBoxLayout>

#include "src/ui/components/elements/FlowLayout/FlowLayout.h"

using synapsys::network::NotifySettings;

namespace {
    /** @brief The "Not muted" chip's id in its group; the lengths take their index. -1 is the group's "none picked". */
    constexpr int kNotMuted = 100;

    QLabel* plain(const QString& text, const char* objectName, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName(QString::fromLatin1(objectName));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    QString levelName(NotifySettings::Level level) {
        switch (level) {
            case NotifySettings::Level::All:     return NotifyDialog::tr("label.notifyLevelAll");
            case NotifySettings::Level::Nothing: return NotifyDialog::tr("label.notifyLevelNothing");
            default:                             return NotifyDialog::tr("label.notifyLevelMentions");
        }
    }

    /** @brief A choice with its note beneath it, lined up with its text. */
    void addChoice(QVBoxLayout* into, QAbstractButton* button, const QString& note, QWidget* parent) {
        auto* option = new QVBoxLayout;
        option->setSpacing(0);
        option->addWidget(button);

        QLabel* l = plain(note, "memberNote", parent);
        QStyleOptionButton opt;
        opt.initFrom(button);
        const int indent = button->style()->subElementRect(QStyle::SE_RadioButtonContents, &opt, button).left();
        l->setContentsMargins(indent, 0, 0, 0);
        option->addWidget(l);
        into->addLayout(option);
    }
}

NotifyDialog::NotifyDialog(NotifySettings::Kind kind, const QString& id, const QString& name,
                           NotifySettings::Level inherited, const QString& inheritedFrom, QWidget* parent)
    : QDialog(parent), start_(NotifySettings::instance().place(kind, id)) {
    setObjectName(QStringLiteral("notifyDialog"));
    const bool category = kind == NotifySettings::Kind::Category;
    setWindowTitle(category ? tr("dialog.notify.titleCategory").arg(name) : tr("dialog.notify.titleChannel").arg(name));
    setMinimumWidth(460);

    auto* v = new QVBoxLayout(this);
    v->setSpacing(8);
    v->addWidget(plain(category ? tr("label.notifyCoversCategory") : tr("label.notifyCoversThreads"), "createChannelWhere", this));
    v->addSpacing(6);

    // Mute: not, for a while, or until turned back on. A mute already running for a while keeps
    // no chip picked, and stays as it is unless one is.
    v->addWidget(plain(tr("label.notifyMuteHeading"), "createChannelSection", this));
    auto* chips = new FlowLayout(nullptr, 6);
    mute_ = new QButtonGroup(this);
    mute_->setExclusive(true);
    auto addChip = [&](const QString& text, int id) {
        auto* chip = new QPushButton(text, this);
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        mute_->addButton(chip, id);
        chips->addWidget(chip);
        return chip;
    };
    QPushButton* notMuted = addChip(tr("label.notMuted"), kNotMuted);
    const QVector<qint64>& lengths = synapsys::ui::notify::muteLengths();
    for (int i = 0; i < lengths.size(); ++i) {
        QPushButton* chip = addChip(synapsys::ui::notify::lengthText(lengths.at(i)), i);
        if (lengths.at(i) == NotifySettings::kForever && start_.mutedUntilMs == NotifySettings::kForever) chip->setChecked(true);
    }
    if (start_.mutedUntilMs == 0) notMuted->setChecked(true);
    v->addLayout(chips);

    muteNote_ = new QLabel(this);
    muteNote_->setObjectName(QStringLiteral("memberNote"));
    muteNote_->setTextFormat(Qt::RichText);
    muteNote_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(muteNote_, &QLabel::linkActivated, this, [notMuted] { notMuted->setChecked(true); });
    v->addWidget(muteNote_);
    connect(mute_, &QButtonGroup::idToggled, this, [this](int, bool on) { if (on) refreshMuteNote(); });
    refreshMuteNote();
    v->addSpacing(8);

    // What it notifies of while not muted: following first, saying what that comes to.
    v->addWidget(plain(tr("label.notifyLevelHeading"), "createChannelSection", this));
    level_ = new QButtonGroup(this);
    const QString follows = inheritedFrom.isEmpty() ? tr("label.notifyFollowDefaults").arg(levelName(inherited))
                                                    : tr("label.notifyFollowCategory").arg(inheritedFrom, levelName(inherited));
    const struct { NotifySettings::Level level; QString title; QString note; } choices[] = {
        { NotifySettings::Level::Follow,   category ? tr("label.notifyLevelDefaults") : tr("label.notifyLevelFollow"), follows },
        { NotifySettings::Level::All,      tr("label.notifyLevelAll"),      tr("label.notifyLevelAllNote") },
        { NotifySettings::Level::Mentions, tr("label.notifyLevelMentions"), tr("label.notifyLevelMentionsNote") },
        { NotifySettings::Level::Nothing,  tr("label.notifyLevelNothing"),  tr("label.notifyLevelNothingNote") },
    };
    for (const auto& c : choices) {
        auto* radio = new QRadioButton(c.title, this);
        level_->addButton(radio, static_cast<int>(c.level));
        radio->setChecked(c.level == start_.level);
        addChoice(v, radio, c.note, this);
    }
    v->addSpacing(8);

    // @everyone and @here, for nothing here.
    everyone_ = new QCheckBox(tr("label.notifyIgnoreEveryone"), this);
    everyone_->setChecked(start_.ignoreEveryone);
    addChoice(v, everyone_, tr("label.notifyIgnoreEveryoneNote"), this);
    v->addSpacing(10);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(plain(tr("label.notifyDeviceOnly"), "memberNote", this), 1);
    auto* cancel = new QPushButton(tr("label.cancelButton"), this);
    cancel->setProperty("class", "secondary");
    auto* done = new QPushButton(tr("button.done"), this);
    done->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(done);
    v->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(done, &QPushButton::clicked, this, &QDialog::accept);
}

void NotifyDialog::refreshMuteNote() {
    // What the picked chip comes to, or the mute already running; a way out while muted.
    const int picked = mute_->checkedId();
    const QVector<qint64>& lengths = synapsys::ui::notify::muteLengths();
    qint64 until = 0;
    if (picked >= 0 && picked < lengths.size())
        until = lengths.at(picked) == NotifySettings::kForever ? NotifySettings::kForever
                                                               : NotifySettings::instance().nowMs() + lengths.at(picked);
    else if (picked == -1)
        until = start_.mutedUntilMs;

    if (until == 0) {
        muteNote_->setText(tr("label.notifyNotMutedNote").toHtmlEscaped());
        return;
    }
    const QColor link = synapsys::theme::ThemeColors::instance().color(QStringLiteral("link"));
    muteNote_->setText(synapsys::ui::notify::mutedText(until).toHtmlEscaped()
                       + QStringLiteral(". <a href=\"unmute\" style=\"color: %1;\">").arg(link.isValid() ? link.name() : QStringLiteral("#d32f2f"))
                       + tr("button.unmuteNow").toHtmlEscaped() + QStringLiteral("</a>"));
}

NotifySettings::Settings NotifyDialog::chosen() const {
    NotifySettings::Settings place = start_;
    place.level = static_cast<NotifySettings::Level>(std::max(0, level_->checkedId()));
    place.ignoreEveryone = everyone_->isChecked();

    const int picked = mute_->checkedId();
    const QVector<qint64>& lengths = synapsys::ui::notify::muteLengths();
    if (picked == kNotMuted) place.mutedUntilMs = 0;
    else if (picked >= 0 && picked < lengths.size())
        place.mutedUntilMs = lengths.at(picked) == NotifySettings::kForever ? NotifySettings::kForever
                                                                            : NotifySettings::instance().nowMs() + lengths.at(picked);
    return place;
}
