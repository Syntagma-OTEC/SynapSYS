/**
 * @file RemoteProfilePanel.cpp
 * @brief Implementation of RemoteProfilePanel.h.
 * @author SashexSRB
 */

#include "RemoteProfilePanel.h"

#include "RequestsView.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/PlainText.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QStyle>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("RemoteProfilePanel", key);
    }

    /** @return A wrapped plain label named @p name. */
    QLabel* label(const char* name, QWidget* parent) {
        auto* l = synapsys::ui::plainLabel(new QLabel(parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }

    /** @return A card of the board's: 10 px in, 6 px between its lines. */
    QFrame* card(QWidget* parent, QVBoxLayout*& lines) {
        auto* c = new QFrame(parent);
        c->setObjectName(QStringLiteral("remoteProfileCard"));
        c->setAttribute(Qt::WA_StyledBackground, true);
        lines = new QVBoxLayout(c);
        lines->setContentsMargins(10, 10, 10, 10);
        lines->setSpacing(6);
        return c;
    }
}

RemoteProfilePanel::RemoteProfilePanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("remoteProfile"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // The board's panel: 16 px over and under, 14 px at the sides, 12 px between its parts.
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(14, 16, 14, 16);
    v->setSpacing(12);

    picture_ = new PersonPicture(64, 22, QStringLiteral("bg-panel"), this);
    v->addWidget(picture_, 0, Qt::AlignLeft);

    auto* who = new QVBoxLayout;
    who->setSpacing(2);
    nameLabel_ = label("remoteProfileName", this);
    addressLabel_ = label("remoteProfileAddress", this);
    who->addWidget(nameLabel_);
    who->addWidget(addressLabel_);
    v->addLayout(who);

    // SERVER: who carries them, and what is not taken from there.
    QVBoxLayout* lines = nullptr;
    QFrame* server = card(this, lines);
    serverHead_ = label("remoteProfileHeading", server);
    serverLine_ = label("remoteProfileLine", server);
    serverNote_ = label("remoteProfileNote", server);
    lines->addWidget(serverHead_);
    lines->addWidget(serverLine_);
    lines->addWidget(serverNote_);
    v->addWidget(server);

    // SAFETY WORDS: compared or not.
    QFrame* words = card(this, lines);
    wordsHead_ = label("remoteProfileHeading", words);
    wordsState_ = label("remoteProfileWords", words);
    lines->addWidget(wordsHead_);
    lines->addWidget(wordsState_);
    v->addWidget(words);

    v->addStretch(1);

    // What their server sees of the two of them.
    foot_ = label("remoteProfileNote", this);
    v->addWidget(foot_);
}

void RemoteProfilePanel::setPerson(const QString& name, const QString& address, const QString& alias, const QString& home,
                                   bool verified, const QString& pictureHash) {
    pictureHash_ = pictureHash;
    name_ = name;
    address_ = address;
    alias_ = alias;
    home_ = home;
    verified_ = verified;
    refresh();
}

void RemoteProfilePanel::refresh() {
    picture_->setPerson(name_, alias_, pictureHash_);
    nameLabel_->setText(name_);
    addressLabel_->setText(address_);

    // One call each: a name holding "%2" stays a name.
    serverHead_->setText(text("label.server"));
    serverLine_->setText(text("label.linkedBy").arg(alias_, home_));
    serverNote_->setText(text("label.serverNote").arg(alias_));
    wordsHead_->setText(text("label.safetyWords"));
    wordsState_->setText(verified_ ? text("label.compared") : text("label.notCompared"));
    wordsState_->setProperty("verified", verified_);
    wordsState_->style()->unpolish(wordsState_);
    wordsState_->style()->polish(wordsState_);
    foot_->setText(text("label.serverSees").arg(alias_));
}

QStringList RemoteProfilePanel::texts() const {
    return { nameLabel_->text(), addressLabel_->text(), serverHead_->text(), serverLine_->text(), serverNote_->text(),
             wordsHead_->text(), wordsState_->text(), foot_->text() };
}

void RemoteProfilePanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) refresh();
    QFrame::changeEvent(event);
}
