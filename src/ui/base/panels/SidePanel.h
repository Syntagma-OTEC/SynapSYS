/**
 * @file SidePanel.h
 * @brief What a kind of channel shows beside it, in the members list's place: one frame for every right sidebar.
 * @author SashexSRB
 *
 * As the inbox is laid out: a title with what may be done beside it, then,
 * when there is more than one part, the parts as tabs over a hairline, the
 * one shown underscored; each part scrolls on its own, its sections under
 * quiet headings. A sidebar with one part has no tab row. An
 * announcements channel's says who may post and which months it has posts
 * in; a list item's, what it is and its details. The panel only lays the
 * parts out; its controller, or the panel built on it, fills them.
 */

#pragma once

#include <QString>
#include <QVector>
#include <QWidget>

class QButtonGroup;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

/**
 * @class SidePanel
 * @brief A title row, tabs when there are two or more, and a scrolling page of headed sections under each.
 */
class SidePanel : public QWidget {
    Q_OBJECT
public:
    explicit SidePanel(QWidget* parent = nullptr);

    /** @brief Its title, in the row at its top; empty for none. It wraps rather than widen the panel. */
    void setTitle(const QString& title);

    /**
     * @brief An action beside the title, quiet as the inbox's Mark all read; it goes with clear().
     * @param words What it says, already translated.
     */
    QPushButton* addAction(const QString& words);

    /** @brief Whether the title row has the way out at its end; closeRequested() when it is clicked. */
    void setClosable(bool closable, const QString& toolTip = QString());

    /** @brief Takes every part away, with its sections, and the actions beside the title; the part last picked is remembered. */
    void clear();

    /**
     * @brief Adds a part at the end, and its tab.
     * @param name Its tab's words, already translated.
     * @param key What it is remembered by, when its name changes (a count in it); its name when empty.
     * @return Its index. The part picked last, by key, is shown again once it is back; the first otherwise.
     */
    int addTab(const QString& name, const QString& key = QString());

    /** @brief Shows a part, as if its tab were clicked. */
    void showTab(int tab);

    /** @brief Scrolls the part shown until @p widget, in it, is in view. */
    void reveal(QWidget* widget);

    /** @brief Shows or hides a part and its tab; a hidden part shown is left for the first one there is. */
    void setTabVisible(int tab, bool visible);

    /**
     * @brief Adds a section at the end of a part, over the foot.
     * @param heading Its heading, already translated; empty for none, where the tab says it already.
     * @param tab The part; -1 for the last one added, a first one made when there is none.
     * @return Where its content goes.
     */
    QVBoxLayout* addSection(const QString& heading, int tab = -1);

    /** @return The foot of a part (-1: the last one), at its bottom under every section: for what ends it, as Delete. */
    QVBoxLayout* foot(int tab = -1);

    /** @return The widget a part's content lies on (-1: the last one): the parent for what goes in it. */
    QWidget* page(int tab = -1);

    /** @brief @p body as the panel's only page, scrolling itself (a list), in place of parts. */
    void setBody(QWidget* body);

    /** @brief @p widget in the title row, before the close, taking @p stretch of its room. */
    void addHeaderWidget(QWidget* widget, int stretch = 0);

signals:
    void closeRequested();

private:
    struct Part {
        QString      name;
        QPushButton* tab = nullptr;
        QWidget*     scroll = nullptr;
        QWidget*     inner = nullptr;
        QVBoxLayout* sections = nullptr;
        QVBoxLayout* foot = nullptr;
        bool         visible = true;
    };

    /** @return The part @p tab means, made first when there is none. */
    Part& partAt(int tab);

    /** @brief Shows part @p tab and lights its tab. */
    void showPart(int tab);

    /** @brief The title row while it has anything, the tab row while two parts or more show. */
    void refreshHeader();

    QWidget*        header_ = nullptr;
    QLabel*         title_ = nullptr;
    QHBoxLayout*    actions_ = nullptr;
    QToolButton*    close_ = nullptr;
    QWidget*        tabBar_ = nullptr;
    QHBoxLayout*    tabRow_ = nullptr;
    QButtonGroup*   tabs_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QVector<Part>   parts_;
    QString         picked_;   ///< The tab last clicked, by name, kept over clear().
};
