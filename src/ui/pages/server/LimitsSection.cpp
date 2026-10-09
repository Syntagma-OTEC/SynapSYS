#include "LimitsSection.h"
#include "src/ui/PlainText.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {
    /** @return A setting's name as the reader sees it; empty for one this client does not know. */
    QString titleOf(const QString& name) {
        if (name == QLatin1String("maxEmoji")) return LimitsSection::tr("label.limitMaxEmoji");
        if (name == QLatin1String("maxAnimatedEmoji")) return LimitsSection::tr("label.limitMaxAnimatedEmoji");
        if (name == QLatin1String("maxStickers")) return LimitsSection::tr("label.limitMaxStickers");
        return {};
    }

    /** @return What a setting does, in a sentence; empty for one this client does not know. */
    QString descriptionOf(const QString& name) {
        if (name == QLatin1String("maxEmoji")) return LimitsSection::tr("label.limitMaxEmojiHelp");
        if (name == QLatin1String("maxAnimatedEmoji")) return LimitsSection::tr("label.limitMaxAnimatedEmojiHelp");
        if (name == QLatin1String("maxStickers")) return LimitsSection::tr("label.limitMaxStickersHelp");
        return {};
    }
}

LimitsSection::LimitsSection(QWidget* parent) : QWidget(parent) {
    setObjectName("limitsSection");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(16);

    auto* intro = new QLabel(tr("label.limitsIntro"), this);
    intro->setObjectName("memberNote");
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto* card = new QFrame(this);
    card->setObjectName("inviteCard");
    rows_ = new QVBoxLayout(card);
    rows_->setContentsMargins(18, 16, 18, 18);
    rows_->setSpacing(14);
    v->addWidget(card);

    // What a refusal says comes from the server: shown as text, never as markup.
    status_ = synapsys::ui::plainLabel(new QLabel(this));
    status_->setObjectName("memberNote");
    status_->setWordWrap(true);
    v->addWidget(status_);
    v->addStretch(1);
}

void LimitsSection::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    status_->clear();
    emit requestSettings();
}

void LimitsSection::onSettings(const QJsonObject& settings) {
    // Rebuilt from what the server says: it decides which settings there are.
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        if (QLayout* l = item->layout()) {
            while (QLayoutItem* inner = l->takeAt(0)) {
                if (inner->widget()) inner->widget()->deleteLater();
                delete inner;
            }
        }
        delete item;
    }
    boxes_.clear();

    // Only the settings this client knows how to explain. One it does not
    // would show the server's own words for it, and could not be told apart
    // from a real setting by anyone reading.
    for (auto it = settings.constBegin(); it != settings.constEnd(); ++it) {
        const QString name = it.key();
        const QJsonObject s = it.value().toObject();
        if (titleOf(name).isEmpty()) continue;

        auto* title = new QLabel(titleOf(name), this);
        title->setObjectName("sectionHeader");
        rows_->addWidget(title);
        if (const QString help = descriptionOf(name); !help.isEmpty()) {
            auto* note = new QLabel(help, this);
            note->setObjectName("memberNote");
            note->setWordWrap(true);
            rows_->addWidget(note);
        }

        auto* line = new QHBoxLayout;
        auto* box = new QSpinBox(this);
        box->setRange(s["min"].toInt(1), s["max"].toInt(1));
        box->setValue(s["value"].toInt());
        box->setObjectName(QStringLiteral("limit_") + name);

        auto* fallback = new QLabel(tr("label.limitDefault").arg(s["default"].toInt()), this);
        fallback->setObjectName("memberNote");

        auto* save = new QPushButton(tr("button.saveLimit"), this);
        save->setProperty("class", "primary");
        save->setEnabled(false);

        connect(box, &QSpinBox::valueChanged, save, [save, initial = s["value"].toInt()](int v) { save->setEnabled(v != initial); });
        connect(save, &QPushButton::clicked, this, [this, name, box, save] {
            save->setEnabled(false);
            status_->clear();
            emit requestSettingUpdate(name, box->value());
        });

        line->addWidget(box);
        line->addWidget(fallback);
        line->addStretch(1);
        line->addWidget(save);
        rows_->addLayout(line);
        boxes_.insert(name, box);
    }
}

void LimitsSection::onRefused(const QString& error) {
    status_->setText(error);
}
