#include "StreamSide.h"
#include "src/ui/BoldSafe.h"
#include "src/theme/Typography.h"

#include "VoicePainting.h"
#include "src/theme/DisplayPrefs.h"
#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/Icons.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

using synapsys::theme::DisplayPrefs;

namespace {
    // Board VCStreamSide.
    constexpr int kRow = 42;
    constexpr int kFace = 30;
    constexpr int kHeading = 32;
    constexpr int kIcon = 16;

    QColor token(const char* name) {
        return synapsys::theme::ThemeColors::instance().color(QString::fromLatin1(name));
    }

    QString t(const char* key) {
        return QCoreApplication::translate("StreamSide", key);
    }
}

// --- People: the call in three groups, painted ------------------------------------

class PeopleList : public QWidget {
public:
    explicit PeopleList(StreamSide* side) : QWidget(side), side_(side) {
        setObjectName(QStringLiteral("streamPeople"));
        setMouseTracking(true);
    }

    void setGroups(const QVector<StreamPerson>& live, const QVector<StreamPerson>& inVoice, const QVector<StreamPerson>& watching) {
        groups_ = { { t("label.streamSideLive"), live }, { t("label.streamSideInVoice"), inVoice },
                    { t("label.streamSideWatching"), watching } };
        setFixedHeight(heightNeeded());
        update();
    }

    void setSpeaking(const QSet<quint64>& ids) {
        for (Group& g : groups_)
            for (StreamPerson& p : g.people) p.speaking = ids.contains(p.userId);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal ratio = devicePixelRatioF();
        QFont caps = font();
        caps = synapsys::theme::textFont(synapsys::theme::Text::Label, caps);
        caps.setWeight(QFont::DemiBold);
        caps.setLetterSpacing(QFont::PercentageSpacing, 104);
        QFont name = font();
        name = synapsys::theme::textFont(synapsys::theme::Text::Body, name);
        QFont detail = font();
        detail = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, detail);

        int y = 0;
        bool any = false;
        for (const Group& g : groups_) {
            if (g.people.isEmpty()) continue;
            any = true;
            p.setFont(caps);
            p.setPen(token("text-muted"));
            p.drawText(QRect(6, y + 10, width() - 12, kHeading - 16), Qt::AlignVCenter | Qt::AlignLeft,
                       g.name.arg(g.people.size()));
            y += kHeading;
            for (const StreamPerson& person : g.people) {
                paintRow(p, person, y, ratio, name, detail);
                y += kRow + 2;
            }
        }
        if (!any) {
            p.setFont(detail);
            p.setPen(token("text-faint"));
            p.drawText(rect().adjusted(6, 10, -6, 0), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, t("label.streamSideEmpty"));
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        const StreamPerson* person = personAt(e->position().toPoint());
        if (!person || person->you || (e->button() != Qt::LeftButton && e->button() != Qt::RightButton)) return;
        emit side_->personMenuRequested(person->userId, e->globalPosition().toPoint());
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const StreamPerson* person = personAt(e->position().toPoint());
        setCursor(person && !person->you ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

private:
    struct Group {
        QString name;  ///< With %1 for how many.
        QVector<StreamPerson> people;
    };

    int heightNeeded() const {
        int h = 0;
        for (const Group& g : groups_)
            if (!g.people.isEmpty()) h += kHeading + int(g.people.size()) * (kRow + 2);
        return std::max(h, 40);
    }

    const StreamPerson* personAt(const QPoint& at) const {
        int y = 0;
        for (const Group& g : groups_) {
            if (g.people.isEmpty()) continue;
            y += kHeading;
            for (const StreamPerson& person : g.people) {
                if (at.y() >= y && at.y() < y + kRow) return &person;
                y += kRow + 2;
            }
        }
        return nullptr;
    }

    void paintRow(QPainter& p, const StreamPerson& person, int y, qreal ratio, const QFont& nameFont, const QFont& detailFont) {
        // Their face, ringed while they talk.
        VoiceFace face;
        face.userId = person.userId;
        face.name = person.name;
        face.username = person.username;
        face.avatar = person.avatar;
        const QRectF faceRect(6, y + (kRow - kFace) / 2.0, kFace, kFace);
        p.drawPixmap(faceRect.topLeft(), voicepaint::face(face, kFace, ratio));
        if (person.speaking) voicepaint::speakingRing(p, faceRect);

        // What they show, muted, or only watching, at the end.
        QVector<QStringView> icons;
        if (person.screen) icons.append(u"screen");
        if (person.camera) icons.append(u"camera");
        if (person.muted) icons.append(u"mic-off");
        if (person.watching) icons.append(u"eye");
        int right = width() - 6;
        for (auto it = icons.crbegin(); it != icons.crend(); ++it) {
            right -= kIcon;
            p.drawPixmap(QPointF(right, y + (kRow - kIcon) / 2.0), synapsys::ui::iconPixmap(*it, kIcon, token("text-muted"), ratio));
            right -= 6;
        }

        // Who, and under it what they show.
        const int left = 6 + kFace + 10;
        const int room = std::max(10, right - left - 4);
        const QString shown = person.you ? t("label.streamSideYou").arg(person.name) : person.name;
        p.setFont(nameFont);
        p.setPen(token("text-primary"));
        if (person.detail.isEmpty()) {
            p.drawText(QRect(left, y, room, kRow), Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(nameFont).elidedText(shown, Qt::ElideRight, room));
            return;
        }
        p.drawText(QRect(left, y + 2, room, 19), Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(nameFont).elidedText(shown, Qt::ElideRight, room));
        p.setFont(detailFont);
        p.setPen(token("text-muted"));
        p.drawText(QRect(left, y + 21, room, 15), Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(detailFont).elidedText(person.detail, Qt::ElideRight, room));
    }

    StreamSide* side_;
    QVector<Group> groups_;
};

// --- The column -------------------------------------------------------------------

StreamSide::StreamSide(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("streamSide"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(8);

    // People · 9 | Chat, on a card like the switch above the channels.
    auto* tabs = new QWidget(this);
    tabs->setObjectName(QStringLiteral("streamSideTabs"));
    tabs->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    auto* row = new QHBoxLayout(tabs);
    row->setContentsMargins(3, 3, 3, 3);
    row->setSpacing(3);
    auto* group = new QButtonGroup(this);
    for (QPushButton** b : { &peopleTab_, &chatTab_ }) {
        *b = new synapsys::ui::BoldSafe<QPushButton>(tabs);
        (*b)->setProperty("class", "sidebarTab");
        (*b)->setCheckable(true);
        (*b)->setFocusPolicy(Qt::NoFocus);
        (*b)->setCursor(Qt::PointingHandCursor);
        group->addButton(*b);
        row->addWidget(*b, 1);
    }
    peopleTab_->setChecked(true);
    column->addWidget(tabs);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(QStringLiteral("streamSidePages"));
    scroll_ = new QScrollArea(pages_);
    scroll_->setObjectName(QStringLiteral("streamPeopleScroll"));
    scroll_->setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll_);
    inner->setObjectName(QStringLiteral("streamPeopleInner"));
    auto* list = new QVBoxLayout(inner);
    list->setContentsMargins(10, 0, 10, 10);
    people_ = new PeopleList(this);
    people_->setParent(inner);
    list->addWidget(people_);
    list->addStretch(1);
    scroll_->setWidget(inner);
    pages_->addWidget(scroll_);

    chatHost_ = new QWidget(pages_);
    chatHost_->setObjectName(QStringLiteral("streamChat"));
    auto* chat = new QVBoxLayout(chatHost_);
    chat->setContentsMargins(0, 0, 0, 0);
    chat->setSpacing(8);
    pages_->addWidget(chatHost_);
    column->addWidget(pages_, 1);

    connect(peopleTab_, &QPushButton::clicked, this, [this] { setTab(Tab::People); });
    connect(chatTab_, &QPushButton::clicked, this, [this] { setTab(Tab::Chat); });
    retranslate();
}

void StreamSide::setPeople(const QVector<StreamPerson>& live, const QVector<StreamPerson>& inVoice,
                           const QVector<StreamPerson>& watching) {
    people_->setGroups(live, inVoice, watching);
    count_ = int(live.size() + inVoice.size() + watching.size());
    retranslate();
}

void StreamSide::setSpeaking(const QSet<quint64>& userIds) {
    people_->setSpeaking(userIds);
}

void StreamSide::setTab(Tab tab) {
    tab_ = tab;
    (tab == Tab::People ? peopleTab_ : chatTab_)->setChecked(true);
    pages_->setCurrentIndex(tab == Tab::People ? 0 : 1);
}

void StreamSide::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}

void StreamSide::retranslate() {
    peopleTab_->setText(t("tab.streamSidePeople").arg(count_));
    chatTab_->setText(t("tab.streamSideChat"));
}
