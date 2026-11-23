/**
 * @file DocsEditor.h
 * @brief Writing a docs page in place: its title, its Markdown, its files, and how it will read.
 * @author SashexSRB
 *
 * The words are typed as Markdown, with buttons for what is typed most. A
 * picture, a video or a file goes where the cursor is, as its place in the
 * words (content/DocsText.h); a link to another page likewise. Preview shows the
 * page as it will read. Saving and leaving are the bar's, over the editor.
 */

#pragma once

#include <QPair>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QBoxLayout;
class QVBoxLayout;
class DocsPageView;
class MarkdownHighlighter;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QStackedWidget;

/**
 * @class DocsEditor
 * @brief The editor of one page.
 */
class DocsEditor : public QWidget {
    Q_OBJECT
public:
    explicit DocsEditor(QWidget* parent = nullptr);

    /**
     * @brief Starts editing a page.
     * @param title Its title; empty for a new one.
     * @param body Its words as Markdown.
     * @param media The tokens of the files it has.
     * @param isNew Whether it is a new page, which is placed here; one that exists is moved in the tree.
     * @param parents For a new page, where it may go: ids and titles, indented by depth.
     * @param parentId For a new page, where it goes to start with; "0" for the top.
     */
    void start(const QString& title, const QString& body, const QStringList& media, bool isNew,
               const QVector<QPair<QString, QString>>& parents = {}, const QString& parentId = QStringLiteral("0"));

    QString title() const;
    QString body() const;

    /** @return The page it goes under, for a new page: "0" for the top. */
    QString parentId() const;

    /** @return Every file it has, new ones too. */
    const QStringList& media() const { return media_; }

    /** @return The ids of the files uploaded while editing. */
    const QStringList& newIds() const { return newIds_; }

    /**
     * @brief Takes files just uploaded and places them where the cursor is, side by side.
     * @param tokens Their tokens, posters included.
     * @param ids Their blobs' ids, posters included.
     */
    void addMedia(const QStringList& tokens, const QStringList& ids);

    /** @brief Types @p words where the cursor is. */
    void insertText(const QString& words);

    /** @brief Says how editing goes, under the editor; empty for nothing. */
    void setStatus(const QString& words);

    /** @return Whether anything was changed since start(). */
    bool isModified() const;

    /** @return The preview, for whoever shows what is in it. */
    DocsPageView* preview() const { return preview_; }

protected:
    /** @brief Narrower margins in a narrow editor, and Write and Preview above the tools so they keep one line. */
    void resizeEvent(QResizeEvent* event) override;

    /** @brief A new theme: the tools' icons in its colours. */
    void changeEvent(QEvent* event) override;

signals:
    /** @brief Picture, video or file: the files to add are to be asked for. */
    void attachRequested();

    /** @brief A link to another page is to be asked for. */
    void pageLinkRequested(const QPoint& globalPos);

    /** @brief The title, words or place changed. */
    void changed();

private:
    /** @brief The editor's column, whose margins narrow with it. */
    QVBoxLayout* column_ = nullptr;
    /** @brief The tools beside Write and Preview, or below them in a narrow editor. */
    QBoxLayout* toolsRow_ = nullptr;
    /** @brief Wraps the selection, or the word at the cursor, in @p before and @p after. */
    void wrap(const QString& before, const QString& after);

    /** @brief Starts each selected line with @p prefix, or takes it off if they all have it. */
    void prefixLines(const QString& prefix);

    /** @brief Writing or reading it back. */
    void showPreview(bool preview);

    /** @brief The tools' icons, in the theme's muted text colour. */
    void tintTools();

    /** @brief The Markdown's marks, links and quotes in the theme's colours, as the composer draws them. */
    void tintSyntax();

    QLineEdit*      title_ = nullptr;
    QWidget*        placeRow_ = nullptr;
    QComboBox*      parent_ = nullptr;
    QPlainTextEdit* body_ = nullptr;
    MarkdownHighlighter* highlighter_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QScrollArea*    previewScroll_ = nullptr;
    DocsPageView*   preview_ = nullptr;
    QPushButton*    write_ = nullptr;
    QPushButton*    read_ = nullptr;
    QPushButton*    pageLink_ = nullptr;
    QVector<QPushButton*> tools_;
    QLabel*         status_ = nullptr;

    QStringList media_;
    QStringList newIds_;
    QString startTitle_;
    QString startBody_;
};
