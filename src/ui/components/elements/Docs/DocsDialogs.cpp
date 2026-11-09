#include "DocsDialogs.h"

#include "src/model/Role.h"
#include "src/ui/Menu.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/ElidedLabel/ElidedLabel.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace docs = synapsys::model::docs;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("DocsDialogs", key); }

    QLabel* sectionLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelSection"));
        l->setTextFormat(Qt::PlainText);
        return l;
    }

    QLabel* noteLabel(const QString& words, QWidget* parent) {
        auto* l = new QLabel(words, parent);
        l->setObjectName(QStringLiteral("createChannelWhere"));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        return l;
    }

    /**
     * @return A button of two lines, a title over what it is, picked as a whole: a template, an export format.
     * @param objectName How the stylesheet names it.
     */
    QPushButton* twoLineButton(const QString& title, const QString& detail, const char* objectName, QWidget* parent) {
        auto* b = new QPushButton(parent);
        b->setObjectName(QString::fromLatin1(objectName));
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setAccessibleName(title);

        auto* lines = new QVBoxLayout(b);
        lines->setContentsMargins(10, 8, 10, 8);
        lines->setSpacing(2);

        // Names are anyone's text: plain, never markup, cut short with an ellipsis; and the clicks are the button's.
        auto* head = new ElidedLabel(b);
        head->setFullText(title);
        head->setToolTip(synapsys::ui::plainToolTip(title));
        head->setObjectName(QString::fromLatin1(objectName) + QStringLiteral("Title"));
        auto* sub = synapsys::ui::plainLabel(new QLabel(detail, b));
        sub->setObjectName(QString::fromLatin1(objectName) + QStringLiteral("Detail"));
        sub->setWordWrap(true);
        for (QLabel* l : { static_cast<QLabel*>(head), sub }) l->setAttribute(Qt::WA_TransparentForMouseEvents);

        lines->addWidget(head);
        lines->addWidget(sub);
        lines->addStretch(1);
        return b;
    }

    /** @brief Fills a grant's choices: Inherit, then the yes the column means, then No. */
    void fillGrant(QComboBox* box, const char* yesKey, docs::Grant current) {
        box->addItem(text("label.docsInherit"), static_cast<int>(docs::Grant::Inherit));
        box->addItem(text(yesKey), static_cast<int>(docs::Grant::Yes));
        box->addItem(text("label.docsGrantNo"), static_cast<int>(docs::Grant::No));
        box->setCurrentIndex(std::max(0, box->findData(static_cast<int>(current))));
    }
}

// --- A new page --------------------------------------------------------------------------

DocsNewPageDialog::DocsNewPageDialog(const QVector<Choice>& choices, bool mayDelete, QWidget* parent)
    : QDialog(parent), choices_(choices) {
    setObjectName(QStringLiteral("docsNewPageDialog"));
    setWindowTitle(text("dialog.docsNewPage.title"));
    setMinimumWidth(440);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);
    root->addWidget(noteLabel(text("label.docsStartFrom"), this));

    // Two to a row, blank picked first.
    auto* grid = new QGridLayout;
    grid->setSpacing(8);
    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
    for (int i = 0; i < choices_.size(); ++i) {
        const Choice& c = choices_[i];
        QPushButton* tile = twoLineButton(c.title, c.description, "docsTemplate", this);
        tile->setChecked(i == 0);
        group_->addButton(tile, i);
        grid->addWidget(tile, i / 2, i % 2);

        // The channel's own go from here, on a right click, for whoever may.
        if (mayDelete && !c.id.isEmpty()) {
            tile->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(tile, &QWidget::customContextMenuRequested, this, [this, tile, id = c.id, name = c.title](const QPoint& at) {
                synapsys::ui::Menu menu(this);
                synapsys::ui::Menu::markDanger(menu.addAction(text("menu.docsDeleteTemplate"), this, [this, tile, id] {
                    if (tile->isChecked() && group_->button(0)) group_->button(0)->setChecked(true);
                    group_->removeButton(tile);
                    tile->hide();
                    emit deleteRequested(id);
                }), u"del");
                menu.exec(tile->mapToGlobal(at));
            });
            tile->setToolTip(text("tooltip.docsTemplateMenu"));
        }
    }
    for (int col = 0; col < 2; ++col) grid->setColumnStretch(col, 1);
    root->addLayout(grid);
    root->addWidget(noteLabel(text("label.docsTemplatesNote").arg(docs::kMaxTemplates), this));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* create = buttons->addButton(text("button.docsCreatePage"), QDialogButtonBox::AcceptRole);
    create->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

DocsNewPageDialog::Choice DocsNewPageDialog::chosen() const {
    const int id = group_->checkedId();
    return id >= 0 && id < choices_.size() ? choices_[id] : Choice{};
}

// --- Who may see a page ------------------------------------------------------------------

DocsAccessDialog::DocsAccessDialog(const QString& pageTitle, const QVector<QPair<quint64, QString>>& roles,
                                   const QVector<docs::AccessRow>& rows, const QString& editors, QWidget* parent)
    : QDialog(parent), roles_(roles) {
    setObjectName(QStringLiteral("docsAccessDialog"));
    setWindowTitle(text("dialog.docsAccess.title"));
    setMinimumWidth(500);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);
    root->addWidget(noteLabel(text("label.docsAccessFor").arg(pageTitle), this));

    // The columns' heads over the rows' choices.
    auto* heads = new QHBoxLayout;
    heads->setSpacing(10);
    heads->addStretch(1);
    for (const char* key : { "label.docsCanReadHead", "label.docsCanEditHead" }) {
        QLabel* head = sectionLabel(text(key), this);
        head->setFixedWidth(130);
        heads->addWidget(head);
    }
    root->addLayout(heads);

    rowsColumn_ = new QVBoxLayout;
    rowsColumn_->setSpacing(6);
    root->addLayout(rowsColumn_);

    // Everyone first, always there; then each role the page names.
    const auto rowOf = [&rows](quint64 roleId) -> std::optional<docs::AccessRow> {
        for (const docs::AccessRow& r : rows) if (r.roleId == roleId) return r;
        return std::nullopt;
    };
    for (const auto& [id, name] : roles_) {
        const auto row = rowOf(id);
        if (id == synapsys::model::kEveryoneRoleId)
            addRow(id, text("label.docsEveryoneWithChannel"), row ? row->read : docs::Grant::Inherit, row ? row->edit : docs::Grant::Inherit);
        else if (row)
            addRow(id, name, row->read, row->edit);
    }

    add_ = new QPushButton(text("button.docsAddRole"), this);
    add_->setObjectName(QStringLiteral("docsAddRole"));
    add_->setCursor(Qt::PointingHandCursor);
    connect(add_, &QPushButton::clicked, this, [this] {
        synapsys::ui::Menu menu(this);
        for (const auto& [id, name] : roles_) {
            const bool named = std::any_of(rows_.cbegin(), rows_.cend(), [id = id](const Row& r) { return r.roleId == id; });
            if (named) continue;
            menu.addAction(synapsys::ui::literalMnemonic(name), this, [this, id = id, name = name] {
                addRow(id, name, docs::Grant::Inherit, docs::Grant::Inherit);
                refreshAdd();
            });
        }
        menu.exec(add_->mapToGlobal(QPoint(0, add_->height())));
    });
    root->addWidget(add_, 0, Qt::AlignLeft);
    refreshAdd();

    root->addWidget(noteLabel(text("label.docsAccessNote"), this));
    if (!editors.isEmpty()) root->addWidget(noteLabel(text("label.docsChannelEditors").arg(editors), this));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* save = buttons->addButton(text("button.docsSaveAccess"), QDialogButtonBox::AcceptRole);
    save->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

void DocsAccessDialog::addRow(quint64 roleId, const QString& name, docs::Grant read, docs::Grant edit) {
    auto* line = new QHBoxLayout;
    line->setSpacing(10);

    auto* who = new ElidedLabel(this);
    who->setFullText(name);
    who->setObjectName(QStringLiteral("docsAccessRole"));
    who->setMinimumWidth(0);
    who->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    who->setToolTip(synapsys::ui::plainToolTip(name));
    line->addWidget(who, 1);

    Row row;
    row.roleId = roleId;
    row.read = new QComboBox(this);
    row.edit = new QComboBox(this);
    fillGrant(row.read, "label.docsCanRead", read);
    fillGrant(row.edit, "label.docsCanEdit", edit);
    for (QComboBox* box : { row.read, row.edit }) {
        box->setFixedWidth(130);
        line->addWidget(box);
    }

    rowsColumn_->addLayout(line);
    rows_.append(row);
}

void DocsAccessDialog::refreshAdd() {
    if (!add_) return;
    const bool more = rows_.size() < std::min<int>(roles_.size(), docs::kMaxAccessRows);
    add_->setVisible(more);
}

QVector<docs::AccessRow> DocsAccessDialog::rows() const {
    QVector<docs::AccessRow> out;
    for (const Row& r : rows_) {
        const docs::AccessRow row{ r.roleId, static_cast<docs::Grant>(r.read->currentData().toInt()),
                                   static_cast<docs::Grant>(r.edit->currentData().toInt()) };
        if (row.read != docs::Grant::Inherit || row.edit != docs::Grant::Inherit) out.append(row);
    }
    return out;
}

// --- Taking a page away -------------------------------------------------------------------

DocsExportDialog::DocsExportDialog(const QString& pageTitle, int below, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("docsExportDialog"));
    setWindowTitle(text("dialog.docsExport.title"));
    setMinimumWidth(400);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(8);
    root->addWidget(noteLabel(pageTitle, this));

    formats_ = new QButtonGroup(this);
    formats_->setExclusive(true);
    const struct { Format format; const char* title; const char* detail; } kinds[] = {
        { Format::Markdown, "label.docsExportMarkdown", "label.docsExportMarkdownDetail" },
        { Format::Pdf, "label.docsExportPdf", "label.docsExportPdfDetail" },
    };
    for (const auto& k : kinds) {
        QPushButton* option = twoLineButton(text(k.title), text(k.detail), "docsExportOption", this);
        option->setChecked(k.format == Format::Markdown);
        formats_->addButton(option, static_cast<int>(k.format));
        root->addWidget(option);
    }

    below_ = new QCheckBox(text("checkbox.docsExportBelow").arg(below), this);
    below_->setChecked(below > 0);
    below_->setVisible(below > 0);
    below_->setCursor(Qt::PointingHandCursor);
    root->addWidget(below_);

    root->addWidget(noteLabel(text("label.docsExportNote"), this));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* save = buttons->addButton(text("button.docsExportSave"), QDialogButtonBox::AcceptRole);
    save->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

DocsExportDialog::Format DocsExportDialog::format() const {
    return formats_->checkedId() == static_cast<int>(Format::Pdf) ? Format::Pdf : Format::Markdown;
}

bool DocsExportDialog::includeBelow() const {
    return below_->isVisible() && below_->isChecked();
}
