#include "DevicePopupParts.h"

#include "src/ui/base/PlainText.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace synapsys::ui {

    QFrame* devicePopupNotes(const QStringList& notes, QWidget* parent) {
        auto* box = new QFrame(parent);
        box->setObjectName("devicePopupNotes");
        auto* v = new QVBoxLayout(box);
        v->setContentsMargins(12, 12, 12, 12);
        v->setSpacing(6);

        // The dot level with the first line of its point.
        for (const QString& note : notes) {
            auto* line = new QHBoxLayout;
            line->setSpacing(8);
            auto* dot = new QFrame(box);
            dot->setObjectName("devicePopupDot");
            dot->setFixedSize(6, 6);
            auto* dotColumn = new QVBoxLayout;
            dotColumn->setContentsMargins(0, 6, 0, 0);
            dotColumn->addWidget(dot);
            dotColumn->addStretch(1);
            line->addLayout(dotColumn);

            auto* text = plainLabel(new QLabel(note, box));
            text->setObjectName("devicePopupNote");
            text->setWordWrap(true);
            line->addWidget(text, 1);
            v->addLayout(line);
        }
        return box;
    }

}
