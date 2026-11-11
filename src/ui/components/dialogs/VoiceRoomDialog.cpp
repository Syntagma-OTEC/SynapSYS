#include "VoiceRoomDialog.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/MemberCard/RolePicker.h"
#include "src/ui/components/elements/MemberCard/RolePill.h"
#include "src/ui/components/elements/ToggleSwitch/ToggleSwitch.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <functional>

using synapsys::model::RoleDef;

namespace {
    /** @brief Most roles a room is kept to, as the server takes them. */
    constexpr int kMaxRoles = 10;

    /** @brief The highest people limit. */
    constexpr int kMaxLimit = 99;

    /** @brief A stage's bounds, as the server takes them. */
    constexpr int kMaxSpeakers = 8;
    constexpr int kMaxAudience = 200;

    QLabel* plain(const QString& words, const char* name, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QLatin1String(name));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /** @return A section's label: small capitals, as the board has them. */
    QLabel* section(const QString& words, QWidget* parent) {
        QLabel* l = plain(words.toUpper(), "createChannelSection", parent);
        l->setWordWrap(false);
        QFont f = l->font();
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        l->setFont(f);
        return l;
    }

    /** @brief A switch with its name and a line under it, at the right. */
    void addSwitchRow(QVBoxLayout* root, QWidget* parent, ToggleSwitch* toggle, const QString& title, const QString& note) {
        auto* row = new QHBoxLayout;
        auto* text = new QVBoxLayout;
        text->setSpacing(2);
        text->addWidget(plain(title, "voiceRoomPttTitle", parent));
        text->addWidget(plain(note, "createChannelWhere", parent));
        row->addLayout(text, 1);
        toggle->setAccessibleName(title);
        row->addWidget(toggle, 0, Qt::AlignVCenter);
        root->addLayout(row);
    }
}

/**
 * @class RoleChips
 * @brief Some roles as chips with an X, and a + that offers the rest: who may join a room, or who goes on its stage.
 */
class RoleChips : public QWidget {
public:
    /** @param fixed Roles always there, first and without an X, with @p fixedNote as their tooltip: none may take them off. */
    RoleChips(synapsys::session::ClientSession* session, const QVector<quint64>& roles, const QString& addTip, QWidget* parent,
              const QVector<quint64>& fixed = {}, const QString& fixedNote = {})
        : QWidget(parent), session_(session), fixed_(fixed), fixedNote_(fixedNote) {
        for (quint64 id : roles)
            if (!fixed_.contains(id)) roles_.append(id);
        setObjectName(QStringLiteral("voiceRoomRoles"));
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 2, 0, 2);
        row->setSpacing(6);
        pills_ = new QWidget(this);
        pills_->setObjectName(QStringLiteral("channelModerationPills"));
        new FlowLayout(pills_, 6);
        row->addWidget(pills_, 1);
        add_ = new QPushButton(QStringLiteral("+"), this);
        add_->setObjectName(QStringLiteral("memberCardAdd"));
        add_->setAccessibleName(addTip);
        add_->setToolTip(addTip);
        add_->setCursor(Qt::PointingHandCursor);
        row->addWidget(add_, 0, Qt::AlignTop);

        picker_ = new RolePicker(this);
        QObject::connect(add_, &QPushButton::clicked, this, [this] {
            if (!session_) return;

            // Any role but @everyone and the dividers, and none already picked.
            QVector<quint64> offered;
            for (const RoleDef& r : session_->roles())
                if (!r.isEveryone() && !r.divider && !roles_.contains(r.id) && !fixed_.contains(r.id)) offered.append(r.id);
            if (offered.isEmpty() || roles_.size() >= kMaxRoles) return;
            picker_->popUp(session_->roles(), offered, QRect(add_->mapToGlobal(QPoint(0, 0)), add_->size()));
        });
        QObject::connect(picker_, &RolePicker::picked, this, [this](const QVector<quint64>& picked) {
            for (quint64 role : picked)
                if (!roles_.contains(role) && roles_.size() < kMaxRoles) roles_.append(role);
            rebuild();
        });
        rebuild();
    }

    QVector<quint64> roles() const { return roles_; }

    /** @brief Told after any change. */
    void onChange(std::function<void()> changed) { changed_ = std::move(changed); }

private:
    void rebuild() {
        QLayout* flow = pills_->layout();
        while (QLayoutItem* item = flow->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
        if (session_) {
            for (quint64 id : std::as_const(fixed_)) {
                const auto role = session_->role(id);
                if (!role) continue;
                auto* pill = new RolePill(role->name, role->color ? QColor::fromRgb(role->color) : QColor(), {}, pills_);
                pill->setNote(fixedNote_);
                flow->addWidget(pill);
            }
            for (quint64 id : std::as_const(roles_)) {
                const auto role = session_->role(id);
                if (!role) continue;
                flow->addWidget(new RolePill(role->name, role->color ? QColor::fromRgb(role->color) : QColor(), [this, id] {
                    roles_.removeAll(id);
                    rebuild();
                }, pills_));
            }
        }
        add_->setEnabled(roles_.size() < kMaxRoles);
        if (changed_) changed_();
    }

    synapsys::session::ClientSession* session_;
    QVector<quint64> fixed_;
    QString fixedNote_;
    QVector<quint64> roles_;
    QWidget* pills_ = nullptr;
    QPushButton* add_ = nullptr;
    RolePicker* picker_ = nullptr;
    std::function<void()> changed_;
};

VoiceRoomDialog::VoiceRoomDialog(synapsys::session::ClientSession* session, const QString& channelName, const Values& values,
                                 bool isNew, bool temporary, bool canDelete, bool offerTemporary, QWidget* parent)
    : QDialog(parent), session_(session) {
    setObjectName(QStringLiteral("voiceRoomDialog"));
    setWindowTitle(tr("dialog.voiceRoom.title"));
    setMinimumWidth(470);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(6);

    // Heading: what this is, and where.
    root->addWidget(plain(windowTitle(), "createChannelTitle", this));
    const QString where = isNew ? tr("label.voiceRoomNewIn").arg(channelName) : tr("label.voiceRoomIn").arg(values.name, channelName);
    root->addWidget(plain(where, "createChannelWhere", this));
    if (temporary) root->addWidget(plain(tr("label.voiceRoomTemporaryNote"), "createChannelWhere", this));
    root->addSpacing(8);

    // Name.
    QLabel* nameLabel = section(tr("label.voiceRoomName"), this);
    root->addWidget(nameLabel);
    name_ = new QLineEdit(values.name, this);
    name_->setMaxLength(kMaxName);
    name_->setPlaceholderText(tr("placeholder.voiceRoomName"));
    nameLabel->setBuddy(name_);
    root->addWidget(name_);
    root->addSpacing(10);

    // Open, or a stage: one switch in two halves, and what it means.
    root->addWidget(section(tr("label.voiceRoomMode"), this));
    auto* segments = new QFrame(this);
    segments->setObjectName(QStringLiteral("reflexSegments"));
    auto* segRow = new QHBoxLayout(segments);
    segRow->setContentsMargins(1, 1, 1, 1);
    segRow->setSpacing(0);
    mode_ = new QButtonGroup(this);
    for (int i = 0; i < 2; ++i) {
        auto* b = new QPushButton(i == 0 ? tr("label.voiceRoomOpen") : tr("label.voiceRoomStage"), segments);
        b->setObjectName(QStringLiteral("reflexSegment"));
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        mode_->addButton(b, i);
        segRow->addWidget(b, 1);
    }
    mode_->button(values.stage ? 1 : 0)->setChecked(true);
    root->addWidget(segments);

    // A stage's own: who goes up, how many may, how many listen, and whether hands go up.
    stageBox_ = new QWidget(this);
    stageBox_->setObjectName(QStringLiteral("voiceRoomStage"));
    auto* stage = new QVBoxLayout(stageBox_);
    stage->setContentsMargins(0, 0, 0, 0);
    stage->setSpacing(6);
    stage->addWidget(plain(tr("label.voiceRoomStageNote"), "createChannelWhere", stageBox_));
    stage->addSpacing(6);
    stage->addWidget(section(tr("label.voiceRoomSpeakerRoles"), stageBox_));
    // The owner is always one of a stage's speakers, whatever the room says; nobody takes that off.
    speakers_ = new RoleChips(session, values.speakerRoles, tr("tooltip.voiceRoomAddSpeakerRole"), stageBox_,
                              { synapsys::model::kOwnerRoleId }, tr("tooltip.voiceRoomOwnerSpeaks"));
    stage->addWidget(speakers_);
    stage->addWidget(plain(tr("label.voiceRoomSpeakerRolesNote"), "createChannelWhere", stageBox_));
    stage->addSpacing(6);

    auto* counts = new QHBoxLayout;
    counts->setSpacing(16);
    const auto number = [this, counts](const QString& name, QSpinBox*& box, int high, int value) {
        auto* column = new QVBoxLayout;
        column->setSpacing(6);
        QLabel* label = section(name, stageBox_);
        column->addWidget(label);
        box = new QSpinBox(stageBox_);
        box->setRange(1, high);
        box->setValue(std::clamp(value, 1, high));
        box->setAccessibleName(name);
        label->setBuddy(box);
        column->addWidget(box);
        counts->addLayout(column, 1);
    };
    number(tr("label.voiceRoomMaxSpeakers"), maxSpeakers_, kMaxSpeakers, values.maxSpeakers);
    number(tr("label.voiceRoomAudience"), audience_, kMaxAudience, values.stage && values.limit > 0 ? values.limit : kMaxAudience);
    stage->addLayout(counts);
    stage->addSpacing(6);
    hands_ = new ToggleSwitch(stageBox_);
    hands_->setChecked(values.hands);
    addSwitchRow(stage, stageBox_, hands_, tr("label.voiceRoomHands"), tr("label.voiceRoomHandsNote"));
    root->addWidget(stageBox_);
    root->addSpacing(10);

    // People limit for an open room: 0 is none.
    limitBox_ = new QWidget(this);
    limitBox_->setObjectName(QStringLiteral("voiceRoomStage"));
    auto* limitColumn = new QVBoxLayout(limitBox_);
    limitColumn->setContentsMargins(0, 0, 0, 0);
    limitColumn->setSpacing(6);
    auto* limitHead = new QHBoxLayout;
    QLabel* limitLabel = section(tr("label.voiceRoomLimit"), this);
    limitHead->addWidget(limitLabel, 1);
    limitValue_ = plain(QString(), "voiceRoomLimitValue", this);
    limitValue_->setWordWrap(false);
    limitHead->addWidget(limitValue_);
    limitColumn->addLayout(limitHead);
    limit_ = new QSlider(Qt::Horizontal, this);
    limit_->setRange(0, kMaxLimit);
    limit_->setValue(values.stage ? 0 : std::clamp(values.limit, 0, kMaxLimit));
    limit_->setAccessibleName(tr("label.voiceRoomLimit"));
    limitLabel->setBuddy(limit_);
    limitColumn->addWidget(limit_);
    auto* legend = new QHBoxLayout;
    legend->addWidget(plain(tr("label.voiceRoomNoLimit"), "createChannelWhere", this), 1);
    QLabel* most = plain(QString::number(kMaxLimit), "createChannelWhere", this);
    most->setWordWrap(false);
    legend->addWidget(most);
    limitColumn->addLayout(legend);
    root->addWidget(limitBox_);
    root->addSpacing(8);

    // Who can join: everyone who may join the channel, or some roles.
    root->addWidget(section(tr("label.voiceRoomWho"), this));
    who_ = new QButtonGroup(this);
    auto addChoice = [this, root](int id, const QString& title, const QString& note) {
        auto* choice = new QRadioButton(title, this);
        who_->addButton(choice, id);
        root->addWidget(choice);
        QLabel* line = plain(note, "createChannelWhere", this);
        line->setContentsMargins(26, 0, 0, 2);
        root->addWidget(line);
    };
    addChoice(0, tr("label.voiceRoomEveryone").arg(channelName), tr("label.voiceRoomEveryoneNote"));
    addChoice(1, tr("label.voiceRoomSomeRoles"), tr("label.voiceRoomSomeRolesNote"));
    who_->button(values.roles.isEmpty() ? 0 : 1)->setChecked(true);

    roles_ = new RoleChips(session, values.roles, tr("tooltip.voiceRoomAddRole"), this);
    roles_->setContentsMargins(26, 0, 0, 0);
    root->addWidget(roles_);
    root->addSpacing(8);

    // Push to talk only.
    ptt_ = new ToggleSwitch(this);
    ptt_->setChecked(values.pttOnly);
    addSwitchRow(root, this, ptt_, tr("label.voiceRoomPtt"), tr("label.voiceRoomPttNote"));

    // Temporary room: those who manage the channel choose; others always make one.
    if (offerTemporary) {
        root->addSpacing(8);
        temporary_ = new ToggleSwitch(this);
        temporary_->setChecked(values.temporary);
        addSwitchRow(root, this, temporary_, tr("label.voiceRoomTemporary"), tr("label.voiceRoomTemporarySwitchNote"));
    }
    root->addSpacing(14);

    // Delete at the left, Cancel and Save at the right.
    auto* buttons = new QHBoxLayout;
    if (!isNew && canDelete) {
        auto* remove = new QPushButton(tr("button.voiceRoomDelete"), this);
        remove->setObjectName(QStringLiteral("voiceRoomDelete"));
        remove->setCursor(Qt::PointingHandCursor);
        connect(remove, &QPushButton::clicked, this, [this] { done(kDeleted); });
        buttons->addWidget(remove);
    }
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel);
    save_ = new QPushButton(tr("button.voiceRoomSave"), this);
    save_->setProperty("class", "primary");
    save_->setDefault(true);
    connect(save_, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(save_);
    root->addLayout(buttons);

    roles_->onChange([this] { refreshState(); });
    connect(name_, &QLineEdit::textChanged, this, &VoiceRoomDialog::refreshState);
    connect(limit_, &QSlider::valueChanged, this, &VoiceRoomDialog::refreshState);
    connect(who_, &QButtonGroup::idToggled, this, &VoiceRoomDialog::refreshState);
    connect(mode_, &QButtonGroup::idToggled, this, &VoiceRoomDialog::refreshState);

    refreshState();
    name_->setFocus();
}

VoiceRoomDialog::Values VoiceRoomDialog::values() const {
    Values v;
    v.name = name_->text().simplified();
    v.stage = mode_->checkedId() == 1;
    v.limit = v.stage ? audience_->value() : limit_->value();
    if (who_->checkedId() == 1) v.roles = roles_->roles();
    v.pttOnly = ptt_->isChecked();
    v.speakerRoles = speakers_->roles();
    v.maxSpeakers = maxSpeakers_->value();
    v.hands = hands_->isChecked();
    v.temporary = temporary_ && temporary_->isChecked();
    return v;
}

void VoiceRoomDialog::refreshState() {
    limitValue_->setText(limit_->value() == 0 ? tr("label.voiceRoomNoLimit") : QString::number(limit_->value()));
    limit_->setAccessibleDescription(limitValue_->text());

    const bool someRoles = who_->checkedId() == 1;
    roles_->setVisible(someRoles);

    // A stage has its audience limit instead of the people limit.
    const bool stage = mode_->checkedId() == 1;
    stageBox_->setVisible(stage);
    limitBox_->setVisible(!stage);

    // Some roles with none picked would let nobody in by themselves.
    save_->setEnabled(!name_->text().simplified().isEmpty() && (!someRoles || !roles_->roles().isEmpty()));
    updateGeometry();  // The overlay fits its card to the roles row coming and going.
}
