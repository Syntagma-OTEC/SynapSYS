/**
 * @file MembersPanel.cpp
 * @brief Implementation of MembersPanel.h.
 * @author SashexSRB
 */

#include "MembersPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/UsersTreeView.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

MembersPanel::MembersPanel(UsersTreeView* list, QWidget* parent) : QFrame(parent), list_(list) {
    setObjectName(QStringLiteral("membersPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    // As wide and as tall as the tree asks: the column's width comes from it.
    setSizePolicy(list->sizePolicy());

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // The head: the title and how many, 12 px in, 44 px high, a line under it.
    head_ = new QWidget(this);
    head_->setObjectName(QStringLiteral("membersHead"));
    head_->setAttribute(Qt::WA_StyledBackground, true);
    head_->setFixedHeight(44);
    auto* h = new QHBoxLayout(head_);
    h->setContentsMargins(12, 0, 12, 0);
    h->setSpacing(8);
    title_ = new ElidedLabel(head_);
    title_->setObjectName(QStringLiteral("membersTitle"));
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    count_ = synapsys::ui::plainLabel(new QLabel(head_));
    count_->setObjectName(QStringLiteral("membersCount"));
    h->addWidget(title_, 1);
    h->addWidget(count_, 0);
    v->addWidget(head_);

    list_->setParent(this);
    v->addWidget(list_, 1);

    // The facts, 14 px 12 px in, 10 px apart, in a scroll area of their own: their wrapped lines never hold the window
    // taller than it is.
    factsScroll_ = new QScrollArea(this);
    factsScroll_->setObjectName(QStringLiteral("membersFactsScroll"));
    factsScroll_->setFrameShape(QFrame::NoFrame);
    factsScroll_->setWidgetResizable(true);
    factsScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // Asks for no height: the panel's wish is the column's least (the tree's policy), and the facts scroll.
    factsScroll_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    factsPage_ = new QWidget(factsScroll_);
    factsPage_->setObjectName(QStringLiteral("membersFacts"));
    factsLayout_ = new QVBoxLayout(factsPage_);
    factsLayout_->setContentsMargins(12, 14, 12, 14);
    factsLayout_->setSpacing(10);
    factsScroll_->setWidget(factsPage_);
    v->addWidget(factsScroll_, 1);

    // The foot: the note in a box, the action under it, 8 px in.
    foot_ = new QWidget(this);
    foot_->setObjectName(QStringLiteral("membersFoot"));
    auto* f = new QVBoxLayout(foot_);
    f->setContentsMargins(8, 4, 8, 10);
    f->setSpacing(8);
    noteBox_ = new QFrame(foot_);
    noteBox_->setObjectName(QStringLiteral("membersNote"));
    noteBox_->setAttribute(Qt::WA_StyledBackground, true);
    auto* n = new QHBoxLayout(noteBox_);
    n->setContentsMargins(10, 10, 10, 10);
    n->setSpacing(8);
    noteIcon_ = new QLabel(noteBox_);
    noteIcon_->setFixedSize(16, 16);
    note_ = synapsys::ui::plainLabel(new QLabel(noteBox_));
    note_->setObjectName(QStringLiteral("membersNoteText"));
    note_->setWordWrap(true);
    note_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    n->addWidget(noteIcon_, 0, Qt::AlignTop);
    n->addWidget(note_, 1);
    f->addWidget(noteBox_);
    action_ = new QPushButton(foot_);
    action_->setObjectName(QStringLiteral("membersAction"));
    action_->setCursor(Qt::PointingHandCursor);
    action_->setAutoDefault(false);
    connect(action_, &QPushButton::clicked, this, &MembersPanel::actionClicked);
    f->addWidget(action_, 0, Qt::AlignLeft);
    v->addWidget(foot_);

    // Hidden widgets ask nothing of the layout: unframed, the panel is the tree's size.
    head_->hide();
    factsScroll_->hide();
    foot_->hide();
    changeEvent(nullptr);
}

void MembersPanel::setFrame(const Frame& frame) {
    if (frame == frame_) return;
    frame_ = frame;

    const bool framed = !frame.title.isEmpty();
    if (property("framed").toBool() != framed) {
        setProperty("framed", framed);
        for (QWidget* w : { static_cast<QWidget*>(this), static_cast<QWidget*>(list_) }) {
            w->style()->unpolish(w);
            w->style()->polish(w);
        }
        // Inside the card's 1 px border, which a property's rule does not make room for.
        layout()->setContentsMargins(QMargins() + (framed ? 1 : 0));
    }

    static_cast<ElidedLabel*>(title_)->setFullText(frame.title);
    count_->setText(frame.count);
    count_->setVisible(!frame.count.isEmpty());
    head_->setVisible(framed);

    note_->setText(frame.note);
    noteBox_->setVisible(!frame.note.isEmpty());
    action_->setText(frame.action);
    action_->setVisible(!frame.action.isEmpty());

    const bool facts = !frame.facts.isEmpty();
    if (facts) showFacts(frame.facts);
    list_->setVisible(!facts);
    factsScroll_->setVisible(facts);
    foot_->setVisible(!facts && (!frame.note.isEmpty() || !frame.action.isEmpty()));
}

void MembersPanel::showFacts(const QVector<Fact>& facts) {
    while (QLayoutItem* item = factsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    const auto& colors = synapsys::theme::ThemeColors::instance();
    for (const Fact& fact : facts) {
        auto* row = new QWidget(factsPage_);
        row->setObjectName(QStringLiteral("membersFact"));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);

        // A 6 px dot, green where it works, amber where it waits.
        auto* dot = new QLabel(row);
        dot->setFixedSize(6, 18);
        QPixmap pm(QSize(6, 6) * devicePixelRatioF());
        pm.setDevicePixelRatio(devicePixelRatioF());
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(colors.color(fact.works ? QStringLiteral("success") : QStringLiteral("warning-icon")));
            p.drawEllipse(QRectF(0, 0, 6, 6));
        }
        dot->setPixmap(pm);
        dot->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);

        auto* text = synapsys::ui::plainLabel(new QLabel(fact.text, row));
        text->setObjectName(QStringLiteral("membersFactText"));
        text->setWordWrap(true);
        text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        h->addWidget(dot, 0, Qt::AlignTop);
        h->addWidget(text, 1);
        factsLayout_->addWidget(row);
    }
    factsLayout_->addStretch(1);
}

bool MembersPanel::showsFacts() const {
    return !factsScroll_->isHidden();
}

QModelIndex MembersPanel::rowOf(const QString& server, const QString& userId) const {
    const QAbstractItemModel* rows = list_->model();
    if (!rows) return {};
    for (int g = 0; g < rows->rowCount(); ++g) {
        const QModelIndex group = rows->index(g, 0);
        for (int r = 0; r < rows->rowCount(group); ++r) {
            const QModelIndex row = rows->index(r, 0, group);
            if (row.data(UsersTreeModel::PeerServerRole).toString() == server && row.data(UsersTreeModel::PeerUserRole).toString() == userId)
                return row;
        }
    }
    return {};
}

QStringList MembersPanel::texts() const {
    QStringList out{ frame_.title };
    if (showsFacts()) {
        for (const Fact& fact : frame_.facts) out << fact.text;
        return out;
    }

    out << frame_.count;
    if (const QAbstractItemModel* rows = list_->model()) {
        for (int g = 0; g < rows->rowCount(); ++g) {
            const QModelIndex group = rows->index(g, 0);
            out << group.data(Qt::DisplayRole).toString();
            for (int r = 0; r < rows->rowCount(group); ++r) {
                const QModelIndex row = rows->index(r, 0, group);
                out << row.data(UsersTreeModel::ShownNameRole).toString() + QStringLiteral(" / ")
                           + row.data(UsersTreeModel::DetailRole).toString();
            }
        }
    }
    out << frame_.note;
    return out;
}

void MembersPanel::changeEvent(QEvent* event) {
    noteIcon_->setPixmap(synapsys::ui::iconPixmap(u"info", 16, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                                  devicePixelRatioF()));
    if (event) QFrame::changeEvent(event);
}
