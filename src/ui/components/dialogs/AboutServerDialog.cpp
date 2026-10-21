#include "AboutServerDialog.h"

#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ServerBadge/ServerBadge.h"

#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("AboutServerDialog", key);
    }

    /** @brief One row of the APOPTOSIS card: what, what it means, and a chip saying how it stands. */
    QWidget* row(const QString& title, const QString& hint, const QString& chip, const char* chipKind, bool first,
                 QWidget* parent) {
        auto* w = new QFrame(parent);
        w->setObjectName("aboutRow");
        w->setProperty("first", first);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(16, 10, 16, 10);
        h->setSpacing(16);

        auto* words = new QVBoxLayout;
        words->setSpacing(2);
        auto* t = new QLabel(title, w);
        t->setObjectName("aboutRowTitle");
        auto* d = new QLabel(hint, w);
        d->setObjectName("aboutRowHint");
        d->setWordWrap(true);
        words->addWidget(t);
        words->addWidget(d);
        h->addLayout(words, 1);

        if (!chip.isEmpty()) {
            auto* c = new QLabel(chip, w);
            c->setObjectName("codesChip");
            c->setProperty("kind", QString::fromLatin1(chipKind));
            h->addWidget(c, 0, Qt::AlignVCenter);
        }
        return w;
    }
}

AboutServerDialog::AboutServerDialog(const Info& info, QWidget* parent) : QDialog(parent) {
    setObjectName("aboutServerDialog");
    setWindowTitle(text("label.title"));
    setMinimumWidth(520);
    setMaximumWidth(620);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 24, 24, 18);
    v->setSpacing(14);

    // Who it is: the badge, its own name and where it is reached.
    auto* top = new QHBoxLayout;
    top->setSpacing(14);
    auto* badge = new QLabel(this);
    badge->setFixedSize(52, 52);
    badge->setPixmap(synapsys::ui::serverBadge(info.name, info.iconBase64, 52, devicePixelRatioF()));
    auto* names = new QVBoxLayout;
    names->setSpacing(3);
    // The server's own words: shown as text, never as markup.
    auto* name = synapsys::ui::plainLabel(new QLabel(info.name, this));
    name->setObjectName("aboutName");
    QStringList meta;
    if (!info.address.isEmpty()) meta << info.address;
    if (info.members >= 0) meta << text("label.members").arg(info.members);
    auto* where = synapsys::ui::plainLabel(new QLabel(meta.join(QStringLiteral(" · ")), this));
    where->setObjectName("aboutMeta");
    names->addWidget(name);
    names->addWidget(where);
    top->addWidget(badge, 0, Qt::AlignTop);
    top->addLayout(names, 1);
    v->addLayout(top);

    if (!info.motd.isEmpty()) {
        auto* motd = synapsys::ui::plainLabel(new QLabel(info.motd, this));
        motd->setObjectName("aboutMotd");
        motd->setWordWrap(true);
        v->addWidget(motd);
    }

    // What the owner can do, and what no code can.
    auto* card = new QFrame(this);
    card->setObjectName("aboutCard");
    auto* c = new QVBoxLayout(card);
    c->setContentsMargins(0, 0, 0, 0);
    c->setSpacing(0);
    auto* heading = new QLabel(text("label.apoptosisHeading"), card);
    heading->setObjectName("aboutCardHeading");
    c->addWidget(heading);
    if (info.codes == 1) {
        c->addWidget(row(text("label.codes"), text("label.codesArmed"), text("chip.armed"), "on", true, card));
        c->addWidget(row(text("label.second"), text("label.secondArmed"), text("chip.armed"), "danger", false, card));
        c->addWidget(row(text("label.unreached"), text("label.unreachedHint"), QString(), "", false, card));
    } else if (info.codes == 0) {
        c->addWidget(row(text("label.off"), text("label.offHint"), text("chip.off"), "off", true, card));
    } else {
        c->addWidget(row(text("label.unknown"), text("label.unknownHint"), QString(), "", true, card));
    }
    v->addWidget(card);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* close = new QPushButton(text("button.close"), this);
    close->setProperty("class", "secondary");
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(close);
    v->addLayout(buttons);
}
