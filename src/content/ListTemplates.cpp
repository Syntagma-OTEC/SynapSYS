#include "ListTemplates.h"

#include <QCoreApplication>
#include <QJsonArray>

#include <initializer_list>

namespace synapsys::utils {

namespace {
    QString text(const char* key) { return QCoreApplication::translate("ListTemplates", key); }

    /** @brief A column's or a label's name and colour; see model::lists::colourOf(). */
    struct Entry { const char* key; int colour; };

    /** @brief A sample item: its title, the column and label it is in by place (-1 for none), and its subtasks. */
    struct Sample { const char* key; int column; int label; std::initializer_list<const char*> subtasks; };

    QJsonObject made(const char* name, std::initializer_list<Entry> columns, std::initializer_list<Entry> labels,
                     std::initializer_list<Sample> items) {
        auto entries = [](std::initializer_list<Entry> list) {
            QJsonArray out;
            for (const Entry& e : list) out.append(QJsonObject{ {"name", text(e.key)}, {"colour", e.colour} });
            return out;
        };

        QJsonArray samples;
        for (const Sample& s : items) {
            QJsonArray subtasks;
            for (const char* key : s.subtasks) subtasks.append(text(key));
            samples.append(QJsonObject{ {"title", text(s.key)}, {"column", s.column}, {"label", s.label}, {"checklist", subtasks} });
        }
        return QJsonObject{ {"name", text(name)}, {"columns", entries(columns)}, {"labels", entries(labels)}, {"items", samples} };
    }
}

QVector<QJsonObject> builtInListTemplates() {
    return {
        made("roadmap.name",
             { { "roadmap.ideas", 0 }, { "roadmap.planned", 1 }, { "roadmap.progress", 2 }, { "roadmap.done", 3 } },
             { { "roadmap.feature", 1 }, { "roadmap.fix", 4 }, { "roadmap.design", 5 } },
             { { "roadmap.sample1", 0, 0, {} }, { "roadmap.sample2", 1, 2, { "roadmap.sample2a", "roadmap.sample2b" } } }),
        made("bugs.name",
             { { "bugs.new", 0 }, { "bugs.confirmed", 2 }, { "bugs.fixing", 1 }, { "bugs.fixed", 3 }, { "bugs.wontfix", 4 } },
             { { "bugs.crash", 4 }, { "bugs.visual", 5 }, { "bugs.slow", 7 } },
             { { "bugs.sample1", 0, -1, { "bugs.sample1a", "bugs.sample1b", "bugs.sample1c" } } }),
        made("chores.name",
             { { "chores.todo", 0 }, { "chores.doing", 2 }, { "chores.done", 3 } },
             { { "chores.kitchen", 6 }, { "chores.shopping", 7 }, { "chores.cleaning", 1 } },
             { { "chores.sample1", 0, 2, {} }, { "chores.sample2", 0, 1, { "chores.sample2a", "chores.sample2b" } } }),
        made("hiring.name",
             { { "hiring.applied", 0 }, { "hiring.interview", 1 }, { "hiring.offer", 2 }, { "hiring.hired", 3 }, { "hiring.no", 4 } },
             { { "hiring.engineering", 1 }, { "hiring.design", 5 }, { "hiring.community", 6 } },
             { { "hiring.sample1", 0, -1, { "hiring.sample1a", "hiring.sample1b", "hiring.sample1c" } } }),
    };
}
}
