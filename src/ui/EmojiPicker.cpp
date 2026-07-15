#include "EmojiPicker.h"
#include <QCoreApplication>
#include <QSpacerItem>
#include <QScrollArea>
#include <QTabBar>

EmojiPicker::EmojiPicker(QWidget *parent)
    : QWidget(parent) {
    QVBoxLayout *layout = new QVBoxLayout(this);

    searchEdit = new QLineEdit(this);
    searchEdit->setPlaceholderText(tr("placeholder.searchEmojis"));
    layout->addWidget(searchEdit);

    tabs = new QTabWidget(this);
    layout ->addWidget(tabs);

    connect (searchEdit, &QLineEdit::textChanged, this, &EmojiPicker::filterEmojis);

    // load JSON from resource
    QFile file(":/jsonResources/assets/emojis.json");
    if (!file.open(QIODevice::ReadOnly)) return;
    QByteArray bytes = file.readAll();
    file.close();

    QJsonParseError err;
    jsonDoc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError) return;

    // build category map
    QJsonArray catArray = jsonDoc.array();
    QString baseDir = QCoreApplication::applicationDirPath() + "/assets/emoji/";

    for (const QJsonValue &catVal : catArray) {
        QJsonObject catObj = catVal.toObject();
        QString catName = catObj.value("cName").toString();

        QJsonArray emojisArray = catObj.value("emojis").toArray();
        QList<EmojiEntry> emojiList;
        for (const QJsonValue &emojiVal : emojisArray) {
            QJsonObject emojiObj = emojiVal.toObject();
            EmojiEntry e;
            e.shortcode = emojiObj.value("shortcode").toString();
            e.svgPath = baseDir + emojiObj.value("path").toString();
            emojiList.append(e);
        }

        QString catIconPath = baseDir + catObj.value("cSvgIconPath").toString();
        tabIcons[catName] = QIcon(catIconPath);
        categories.append({catName, emojiList});
    }

    buildTabs();

    QTabBar *bar = tabs->tabBar();
    for (int i = 0; i < bar->count(); ++i) {
        bar->setTabText(i, "");
    }
    bar->setIconSize(QSize(30,30));
    bar->setStyleSheet(
                "QTabBar::tab { width: 35px; height: 36px; padding-left: 5px; padding-top: 2px; margin: 0px; }"
                );
}

void EmojiPicker::buildTabs() {
    for (const Category &cat : categories) {
        QWidget *tab = new QWidget();
        QGridLayout *grid = new QGridLayout(tab);
        grid->setSpacing(2);
        grid->setContentsMargins(0,0,0,0);

        const QString &catName = cat.name;
        const QList<EmojiEntry> &emojiList = cat.emojis;
        int row = 0, col = 0;

        for (const EmojiEntry &emoji : emojiList) {
            QPushButton *btn = new QPushButton(tab);
            btn->setFixedSize(32,32);
            btn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            btn->setFlat(true);
            btn->setStyleSheet(
                "QPushButton {"
                "    border: none;"
                "    background: transparent;"
                "    padding: 0px;"
                "    margin: 0px;"
                "}"
                "QPushButton:hover {"
                "    background: rgba(0, 0, 0, 10%);"  // Optional very light hover tint
                "}"
                "QPushButton:pressed {"
                "    background: rgba(0, 0, 0, 20%);"
                "}"
            );

            QPixmap pixmap(32,32);
            pixmap.fill(Qt::transparent);
            QPainter painter(&pixmap);
            QSvgRenderer renderer(emoji.svgPath);
            renderer.render(&painter);
            btn->setIcon(QIcon(pixmap));
            btn->setIconSize(QSize(32,32));
            btn->setProperty("shortcode", emoji.shortcode);

            connect(btn, &QPushButton::clicked, [this, btn]() {
                emit emojiSelected(btn->property("shortcode").toString());
            });

            allButtons.append(btn);
            grid->addWidget(btn, row, col);
            col++;
            if (col>=10) {col = 0; row++;}
        }

        int totalRows = row + (col > 0 ? 1 : 0);

        QSpacerItem *verticalSpacer = new QSpacerItem(20, 40, QSizePolicy::Minimum, QSizePolicy::Expanding);
        grid->addItem(verticalSpacer, totalRows, 0, 1, 10);

        tab->setLayout(grid);
        tab->setMinimumWidth(320);

        tabs->setStyleSheet(
            "QTabBar::tab {"
            "    width: 36px;"
            "    height: 36px;"
            "    padding: 0px;"
            "    margin: 0px;"
            "}"
            "QTabBar::tab:selected { margin-bottom: 0px; }"
        );

        QScrollArea *scrollArea = new QScrollArea();
        scrollArea->setWidget(tab);
        scrollArea->setWidgetResizable(true);
        scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scrollArea->setFrameShape(QFrame::NoFrame);
        scrollArea->setStyleSheet("QScrollArea {background: transparent;}");

        scrollArea->setMaximumHeight(440);

        tabs->addTab(scrollArea, QIcon(tabIcons[catName]), "");
    }
}

void EmojiPicker::filterEmojis(const QString &text) {
    QString query = text.toLower();
    for (QPushButton *btn : allButtons) {
        QString sc = btn->property("shortcode").toString().toLower();
        btn->setVisible(query.isEmpty() || sc.contains(query));
    }
}
