#include "CreateChannelDialog.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/pages/server/PrivateAccessBox.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QTextLayout>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using synapsys::model::ChannelType;

namespace {
    /** @brief The least width of a kind's card, and the gap between cards. */
    constexpr int kTypeCardWidth = 180;
    constexpr int kTypeGap = 8;

    constexpr int kMaxName = 100; ///< As the server takes them.
    constexpr int kGlyph = 20;

    QColor themed(const char* role) {
        return synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
    }

    /** @return A section's label as the board has them: small capitals, spaced a little apart. */
    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words.toUpper(), parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        QFont f = l->font();
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        l->setFont(f);
        return l;
    }

    QString typeName(ChannelType t) {
        switch (t) {
            case ChannelType::Voice:     return CreateChannelDialog::tr("label.typeVoice");
            case ChannelType::Streaming: return CreateChannelDialog::tr("label.typeStreaming");
            case ChannelType::Announcements: return CreateChannelDialog::tr("label.typeAnnouncements");
            case ChannelType::Forum:     return CreateChannelDialog::tr("label.typeForum");
            case ChannelType::Docs:      return CreateChannelDialog::tr("label.typeDocs");
            case ChannelType::List:      return CreateChannelDialog::tr("label.typeList");
            case ChannelType::Media:     return CreateChannelDialog::tr("label.typeMedia");
            case ChannelType::Calendar:  return CreateChannelDialog::tr("label.typeCalendar");
            case ChannelType::Scheduling: return CreateChannelDialog::tr("label.typeScheduling");
            case ChannelType::Rules:     return CreateChannelDialog::tr("label.typeRules");
            case ChannelType::Roles:     return CreateChannelDialog::tr("label.typeRoles");
            default:                     return CreateChannelDialog::tr("label.typeText");
        }
    }

    QString typeDescription(ChannelType t) {
        switch (t) {
            case ChannelType::Voice:     return CreateChannelDialog::tr("label.typeVoiceDescription");
            case ChannelType::Streaming: return CreateChannelDialog::tr("label.typeStreamingDescription");
            case ChannelType::Announcements: return CreateChannelDialog::tr("label.typeAnnouncementsDescription");
            case ChannelType::Forum:     return CreateChannelDialog::tr("label.typeForumDescription");
            case ChannelType::Docs:      return CreateChannelDialog::tr("label.typeDocsDescription");
            case ChannelType::List:      return CreateChannelDialog::tr("label.typeListDescription");
            case ChannelType::Media:     return CreateChannelDialog::tr("label.typeMediaDescription");
            case ChannelType::Calendar:  return CreateChannelDialog::tr("label.typeCalendarDescription");
            case ChannelType::Scheduling: return CreateChannelDialog::tr("label.typeSchedulingDescription");
            case ChannelType::Rules:     return CreateChannelDialog::tr("label.typeRulesDescription");
            case ChannelType::Roles:     return CreateChannelDialog::tr("label.typeRolesDescription");
            default:                     return CreateChannelDialog::tr("label.typeTextDescription");
        }
    }

    /**
     * @class TypeCard
     * @brief One kind: its glyph, its name, and a line on what it is for. Checked when picked.
     */
    class TypeCard : public QAbstractButton {
    public:
        TypeCard(ChannelType type, QWidget* parent) : QAbstractButton(parent), type_(type) {
            setCheckable(true);
            setCursor(Qt::PointingHandCursor);
            setText(typeName(type));
            setToolTip(typeDescription(type));
            setAccessibleName(typeName(type));
            setAccessibleDescription(typeDescription(type));
            setMinimumSize(kTypeCardWidth, cardHeight());
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }

        QSize sizeHint() const override { return QSize(200, cardHeight()); }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing, true);

            // A kind that cannot be made here, greyed.
            if (!isEnabled()) p.setOpacity(0.45);

            const bool on = isChecked();
            const QRectF frame = QRectF(rect()).adjusted(1, 1, -1, -1);
            QPainterPath path;
            path.addRoundedRect(frame, 8, 8);
            QColor fill = on ? themed("accent") : themed("bg-elevated");
            if (on) fill.setAlpha(60);
            p.fillPath(path, fill);

            p.setPen(QPen(on ? themed("accent") : (underMouse() ? themed("border-hover") : themed("border")), on ? 2 : 1));
            p.drawPath(path);

            const QColor bright = themed("text-bright");
            const QColor muted = themed("text-muted");
            p.drawPixmap(QRect(12, 12, kGlyph, kGlyph),
                         ChannelItemDelegate::typeGlyph(type_, kGlyph, on ? bright : muted, devicePixelRatioF()));

            const int x = 12 + kGlyph + 10;
            const int w = width() - x - 10;

            const QFont title = titleFont();
            p.setFont(title);
            p.setPen(bright);
            const QFontMetrics tm(title);
            p.drawText(QRect(x, 10, w, tm.height()), Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(text(), Qt::ElideRight, w));

            // The description in the lines there are room for; a longer one ends in an ellipsis, whole in the tooltip.
            const QFont small = smallFont();
            p.setFont(small);
            p.setPen(muted);
            const QFontMetrics sm(small);
            const int top = 10 + tm.height() + 2;
            const int lines = std::max(1, (height() - top - 10) / sm.lineSpacing());
            QTextLayout layout(typeDescription(type_), small);
            layout.beginLayout();
            QStringList shown;
            for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
                line.setLineWidth(w);
                const QString part = typeDescription(type_).mid(line.textStart());
                if (shown.size() == lines - 1) {
                    shown << sm.elidedText(part.simplified(), Qt::ElideRight, w);
                    break;
                }
                shown << part.left(line.textLength()).trimmed();
            }
            layout.endLayout();
            for (int i = 0; i < shown.size(); ++i)
                p.drawText(QRect(x, top + i * sm.lineSpacing(), w, sm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter, shown.at(i));
        }

        void enterEvent(QEnterEvent* e) override { QAbstractButton::enterEvent(e); update(); }
        void leaveEvent(QEvent* e) override { QAbstractButton::leaveEvent(e); update(); }

    private:
        QFont titleFont() const {
            QFont f = font();
            f.setWeight(QFont::DemiBold);
            return f;
        }

        QFont smallFont() const {
            QFont f = font();
            f = synapsys::theme::textFont(synapsys::theme::Text::Meta, f);
            return f;
        }

        /** @brief The title and two lines of description, with room around them. */
        int cardHeight() const {
            return 10 + QFontMetrics(titleFont()).height() + 2 + 2 * QFontMetrics(smallFont()).lineSpacing() + 12;
        }

        ChannelType type_;
    };
}

CreateChannelDialog::CreateChannelDialog(const QString& categoryName, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("createChannelDialog"));
    setWindowTitle(tr("dialog.createChannel.title"));
    setMinimumWidth(620);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);
    root_ = root;

    // Its own heading, as the board has it: the title large, where it goes under it.
    auto* heading = new QVBoxLayout;
    heading->setSpacing(4);

    auto* title = new QLabel(windowTitle(), this);
    title->setObjectName(QStringLiteral("createChannelTitle"));
    title->setTextFormat(Qt::PlainText);
    heading->addWidget(title);

    auto* where = new QLabel(tr("label.inCategory").arg(categoryName), this);
    where->setObjectName(QStringLiteral("createChannelWhere"));
    where->setTextFormat(Qt::PlainText);
    heading->addWidget(where);

    root->addLayout(heading);
    root->addSpacing(6);

    auto* typeLabel = sectionLabel(tr("label.channelType"), this);
    root->addWidget(typeLabel);

    // The kinds that can be made now; the rest join as they are built.
    auto* grid = new QGridLayout;
    grid->setSpacing(kTypeGap);
    typeGrid_ = grid;
    types_ = new QButtonGroup(this);
    types_->setExclusive(true);

    int n = 0;
    for (ChannelType t : synapsys::model::allChannelTypes()) {
        if (!synapsys::model::canCreateChannelType(t)) continue;

        auto* card = new TypeCard(t, this);
        types_->addButton(card, static_cast<int>(t));
        grid->addWidget(card, n / typeColumns_, n % typeColumns_);
        typeCards_.append(card);
        ++n;
    }

    types_->button(static_cast<int>(ChannelType::Text))->setChecked(true);
    root->addLayout(grid);

    auto* nameLabel = sectionLabel(tr("label.channelName"), this);
    root->addSpacing(6);
    root->addWidget(nameLabel);

    name_ = new QLineEdit(this);
    name_->setMaxLength(kMaxName);
    name_->setPlaceholderText(tr("placeholder.channelName"));
    nameLabel->setBuddy(name_);
    root->addWidget(name_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    create_ = buttons->addButton(tr("button.createChannel"), QDialogButtonBox::AcceptRole);
    create_->setDefault(true);
    create_->setEnabled(false);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(name_, &QLineEdit::textChanged, this, [this] { create_->setEnabled(!name().isEmpty()); });

    root->addSpacing(6);
    root->addWidget(buttons);

    name_->setFocus();
}

ChannelType CreateChannelDialog::type() const {
    return static_cast<ChannelType>(types_->checkedId());
}

QString CreateChannelDialog::name() const {
    return name_->text().trimmed();
}

void CreateChannelDialog::setTypeUnavailable(ChannelType type, const QString& why) {
    QAbstractButton* card = types_->button(static_cast<int>(type));
    if (!card) return;

    if (card->isChecked()) types_->button(static_cast<int>(ChannelType::Text))->setChecked(true);
    card->setEnabled(false);
    card->setToolTip(why);
    card->setAccessibleDescription(why);
}

void CreateChannelDialog::offerPrivate(bool allowed, const QVector<SubjectPicker::Candidate>& roles,
                                       const QVector<SubjectPicker::Candidate>& members,
                                       std::function<bool(const QVector<synapsys::model::Overwrite>&)> keepsSight) {
    privateOffered_ = true;
    privateAllowed_ = allowed;
    roles_ = roles;
    members_ = members;
    keepsSight_ = std::move(keepsSight);

    if (!picker_) {
        picker_ = new SubjectPicker(this);

        // Let in, up to as many members as a set may name.
        connect(picker_, &SubjectPicker::picked, this, [this](const QVector<synapsys::model::Overwrite>& picked) {
            int named = static_cast<int>(std::count_if(access_.cbegin(), access_.cend(), [](const auto& w) { return w.member; }));
            bool full = false;
            for (const synapsys::model::Overwrite& who : picked) {
                if (who.member && named >= synapsys::model::kMaxMemberOverwrites) {
                    full = true;
                    continue;
                }
                named += who.member ? 1 : 0;
                access_.append(who);
            }
            refreshPrivate();

            if (full)
                synapsys::ui::showNotice(this, QMessageBox::Information,
                                         QCoreApplication::translate("ChannelsSection", "messageBox.tooManyMembers.title"),
                                         QCoreApplication::translate("ChannelsSection", "messageBox.tooManyMembers.body")
                                             .arg(synapsys::model::kMaxMemberOverwrites));
        });
    }
    refreshPrivate();
}

void CreateChannelDialog::refreshPrivate() {
    if (!privateOffered_) return;

    // Each one let in by the name the picker offered it under.
    const auto describe = [this](const synapsys::model::Overwrite& who) -> PrivateAccessBox::Entry {
        for (const QVector<SubjectPicker::Candidate>* list : { &roles_, &members_ })
            for (const SubjectPicker::Candidate& c : *list)
                if (c.who.sameSubject(who)) return { who, c.name, c.colour, privateAllowed_ };
        return { who, QString(), QColor(), privateAllowed_ };
    };

    PrivateAccessBox::Look look;
    look.isPrivate = private_;
    look.canToggle = privateAllowed_;
    look.canAdd = privateAllowed_;
    if (!privateAllowed_) look.note = tr("label.privateNeedsPermission");
    for (const synapsys::model::Overwrite& who : std::as_const(access_)) look.access.append(describe(who));

    // In place of the last one, which goes later: its switch may still be in its click.
    auto* box = new PrivateAccessBox(look, this);
    if (privateBox_) {
        root_->replaceWidget(privateBox_, box);
        privateBox_->hide();
        privateBox_->deleteLater();
    } else {
        root_->insertWidget(root_->indexOf(name_) + 1, box);
        root_->insertSpacing(root_->indexOf(box), 6);
    }
    privateBox_ = box;

    connect(box, &PrivateAccessBox::toggled, this, [this](bool on, const QRect& anchor) {
        private_ = on;
        refreshPrivate();

        // Made private: who may still see it is picked next.
        if (on) openPicker(anchor);
    });
    connect(box, &PrivateAccessBox::addRequested, this, &CreateChannelDialog::openPicker);
    connect(box, &PrivateAccessBox::removed, this, [this](const synapsys::model::Overwrite& who) {
        access_.erase(std::remove_if(access_.begin(), access_.end(), [&](const auto& w) { return w.sameSubject(who); }), access_.end());
        refreshPrivate();
    });
}

void CreateChannelDialog::openPicker(const QRect& anchor) {
    if (!privateAllowed_ || !picker_) return;

    const auto fresh = [this](const QVector<SubjectPicker::Candidate>& from) {
        QVector<SubjectPicker::Candidate> out;
        for (const SubjectPicker::Candidate& c : from)
            if (std::none_of(access_.cbegin(), access_.cend(), [&](const auto& w) { return w.sameSubject(c.who); })) out.append(c);
        return out;
    };
    picker_->popUp(fresh(roles_), fresh(members_), anchor);
}

void CreateChannelDialog::accept() {
    if (name().isEmpty()) return;

    // Private and out of the user's own sight: asked first, as it cannot be taken back from where they are.
    if (private_ && !confirmed_ && keepsSight_ && !keepsSight_(access_)) {
        synapsys::ui::askToConfirm(this, tr("messageBox.createHidden.title"), tr("messageBox.createHidden.body").arg(name()), [this] {
            confirmed_ = true;
            accept();
        });
        return;
    }
    QDialog::accept();
}

void CreateChannelDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);

    // As many columns as the cards fit in, beside the dialog's margins.
    const QMargins margins = layout() ? layout()->contentsMargins() : QMargins();
    const int room = width() - margins.left() - margins.right() + kTypeGap;
    const int columns = std::clamp(room / (kTypeCardWidth + kTypeGap), 1, 3);
    if (columns != typeColumns_) placeTypes(columns);
}

void CreateChannelDialog::placeTypes(int columns) {
    typeColumns_ = columns;
    for (QWidget* card : std::as_const(typeCards_)) typeGrid_->removeWidget(card);
    for (int n = 0; n < typeCards_.size(); ++n) typeGrid_->addWidget(typeCards_[n], n / columns, n % columns);
}
