/**
 * @file DocsDialogs.h
 * @brief A docs channel's pop-ups: a new page from a template, who may see a page, and taking a page away as a file.
 * @author SashexSRB
 *
 * Each only asks: what is picked goes back to DocsController, which seals,
 * sends and writes. A page's access rows can only narrow what the channel
 * lets someone do; the server holds to that whatever is sent.
 */

#pragma once

#include "src/model/Docs.h"

#include <QDialog>
#include <QPair>
#include <QString>
#include <QVector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QGridLayout;
class QPushButton;
class QVBoxLayout;

/**
 * @class DocsNewPageDialog
 * @brief The templates a new page may start from: blank, the four built in, and the channel's own.
 */
class DocsNewPageDialog : public QDialog {
    Q_OBJECT
public:
    /** @brief One template to pick. */
    struct Choice {
        QString id;            ///< A kept template's id; empty for blank and the built-in ones.
        QString title;
        QString description;
        QString body;          ///< What the page starts with.
    };

    /**
     * @param choices Blank first, then the built-in ones, then the channel's.
     * @param mayDelete Whether the channel's own may be removed from here.
     */
    DocsNewPageDialog(const QVector<Choice>& choices, bool mayDelete, QWidget* parent = nullptr);

    /** @return The template picked. */
    Choice chosen() const;

signals:
    /** @brief A kept template is to be removed; the dialog has already let it go. */
    void deleteRequested(const QString& templateId);

private:
    QVector<Choice> choices_;
    QButtonGroup* group_ = nullptr;
};

/**
 * @class DocsAccessDialog
 * @brief Who may read a page and edit it, role by role; pages below it follow.
 */
class DocsAccessDialog : public QDialog {
    Q_OBJECT
public:
    /**
     * @param pageTitle The page's title, plain text.
     * @param roles Every role that may be named, ids and names, @everyone first.
     * @param rows The page's own rows as they are.
     * @param editors The roles that may write pages in the channel at all, named; empty for everyone who sees it.
     */
    DocsAccessDialog(const QString& pageTitle, const QVector<QPair<quint64, QString>>& roles,
                     const QVector<synapsys::model::docs::AccessRow>& rows, const QString& editors, QWidget* parent = nullptr);

    /** @return The page's rows as set here: the ones that say something. */
    QVector<synapsys::model::docs::AccessRow> rows() const;

private:
    struct Row {
        quint64 roleId = 0;
        QComboBox* read = nullptr;
        QComboBox* edit = nullptr;
    };

    /** @brief Adds a role's row, its choices as given. */
    void addRow(quint64 roleId, const QString& name, synapsys::model::docs::Grant read, synapsys::model::docs::Grant edit);

    /** @brief The "Add a role" menu offers only roles that have no row yet. */
    void refreshAdd();

    QVector<QPair<quint64, QString>> roles_;
    QVector<Row> rows_;
    QVBoxLayout* rowsColumn_ = nullptr;
    QPushButton* add_ = nullptr;
};

/**
 * @class DocsExportDialog
 * @brief How to take a page away: Markdown or PDF, with the pages below it or not.
 */
class DocsExportDialog : public QDialog {
    Q_OBJECT
public:
    enum class Format { Markdown, Pdf };

    /**
     * @param pageTitle The page's title, plain text.
     * @param below How many pages are below it.
     */
    DocsExportDialog(const QString& pageTitle, int below, QWidget* parent = nullptr);

    Format format() const;

    /** @return Whether the pages below go too. */
    bool includeBelow() const;

private:
    QButtonGroup* formats_ = nullptr;
    QCheckBox* below_ = nullptr;
};
