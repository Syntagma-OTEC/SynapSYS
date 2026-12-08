/** @file DocsParts.h @brief What the docs controllers' files share: their words and the side panel's links. */
#pragma once

#include "src/ui/base/PlainText.h"

#include <QCoreApplication>
#include <QPushButton>

namespace synapsys::controller {

namespace {
    using synapsys::ui::plainLabel;

    inline QString text(const char* key) { return QCoreApplication::translate("DocsController", key); }

    inline QPushButton* linkButton(const QString& words, QWidget* parent) {
        // Names in it are other people's: an '&' shows, and is no shortcut.
        auto* b = new QPushButton(synapsys::ui::literalMnemonic(words), parent);
        b->setObjectName(QStringLiteral("sidePanelLink"));
        b->setCursor(Qt::PointingHandCursor);
        return b;
    }
}

}
