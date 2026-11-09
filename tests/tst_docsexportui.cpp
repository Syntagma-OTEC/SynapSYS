#include <QtTest>

#include "src/ui/components/elements/Docs/ExportDocument.h"
#include "src/ui/pages/server/reflexes/FieldGrid.h"

#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextImageFormat>
#include <QUrl>

using namespace synapsys::ui;

class TestDocsExportUi : public QObject {
    Q_OBJECT

    /** @return The names of the images a document holds, in order. */
    static QStringList imagesIn(QTextDocument& document) {
        QStringList names;
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                if (it.fragment().charFormat().isImageFormat()) names << it.fragment().charFormat().toImageFormat().name();
        return names;
    }

private slots:
    void loadsNothingItWasNotGiven() {
        auto document = docsexport::makeDocument();
        QVERIFY(document->resource(QTextDocument::ImageResource, QUrl(QStringLiteral("file:///etc/hostname"))).isNull());
        QVERIFY(document->resource(QTextDocument::ImageResource, QUrl(QStringLiteral("//attacker.example/share/a.png"))).isNull());

        // What the export added itself is found.
        document->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("picture-1")), QImage(10, 10, QImage::Format_RGB32));
        QVERIFY(!document->resource(QTextDocument::ImageResource, QUrl(QStringLiteral("picture-1"))).isNull());
    }

    void foreignImagesAreDropped() {
        auto document = docsexport::makeDocument();
        docsexport::setMarkdown(*document, QStringLiteral(
            "before ![a](file:///home/victim/x.png) middle ![b](picture-1) ![c](//attacker.example/s/a.png) after"));

        QCOMPARE(imagesIn(*document), QStringList{ QStringLiteral("picture-1") });
        QVERIFY(document->toPlainText().contains(QStringLiteral("before")));
        QVERIFY(document->toPlainText().contains(QStringLiteral("after")));
    }

    void htmlImagesAreNotTaken() {
        auto document = docsexport::makeDocument();
        docsexport::setMarkdown(*document, QStringLiteral("text <img src=\"file:///home/victim/x.png\"> more <b>bold</b>"));

        QVERIFY(imagesIn(*document).isEmpty());
    }

    void widePicturesAreFitted() {
        auto document = docsexport::makeDocument();
        docsexport::setMarkdown(*document, QStringLiteral("![a](picture-1)"));
        // After the words: setting them clears a document's resources.
        document->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("picture-1")), QImage(2000, 1000, QImage::Format_RGB32));
        docsexport::fitPictures(*document, 500);

        for (QTextBlock block = document->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                if (it.fragment().charFormat().isImageFormat()) {
                    const QTextImageFormat format = it.fragment().charFormat().toImageFormat();
                    QCOMPARE(format.width(), 500.0);
                    QCOMPARE(format.height(), 250.0);
                    return;
                }
        QFAIL("the picture is gone");
    }

    void aCheckboxFieldHidesAloneAndTheGridStays() {
        // A checkbox without a name sits in the grid itself: hiding it must not hide the grid and the fields beside it.
        QWidget card;
        auto* grid = new reflexes::FieldGrid(&card);
        auto* name = new QComboBox;
        grid->addField(QStringLiteral("Name"), name);
        auto* box = new QCheckBox(QStringLiteral("Private"));
        grid->addField(QString(), box);
        card.show();
        QVERIFY(QTest::qWaitForWindowExposed(&card));
        QVERIFY(grid->isVisible());

        reflexes::FieldGrid::setFieldVisible(box, false);
        QVERIFY(grid->isVisible());
        QVERIFY(name->isVisible());
        QVERIFY(box->isHidden());

        reflexes::FieldGrid::setFieldVisible(box, true);
        QVERIFY(grid->isVisible());
        QVERIFY(box->isVisible());
    }

    void aNamedFieldHidesWithItsName() {
        QWidget card;
        auto* grid = new reflexes::FieldGrid(&card);
        auto* combo = new QComboBox;
        QWidget* field = grid->addField(QStringLiteral("For"), combo);
        card.show();
        QVERIFY(QTest::qWaitForWindowExposed(&card));

        reflexes::FieldGrid::setFieldVisible(combo, false);
        QVERIFY(field->isHidden());
        QVERIFY(grid->isVisible());

        reflexes::FieldGrid::setFieldVisible(combo, true);
        QVERIFY(field->isVisible());
    }
};

QTEST_MAIN(TestDocsExportUi)
#include "tst_docsexportui.moc"
