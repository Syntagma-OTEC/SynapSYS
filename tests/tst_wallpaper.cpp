/**
 * @file tst_wallpaper.cpp
 * @brief The wallpaper's import and blur, and the theme colours hand-painted surfaces read.
 *
 * Runs in Qt's test mode, so the picture is written under a test directory
 * and never into the real application data.
 */

#include <QtTest>
#include <QPainter>
#include <QTemporaryDir>
#include "src/theme/ThemeColors.h"
#include "src/theme/Wallpaper.h"

using namespace synapsys::theme;

class TestWallpaper : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_wallpaper"));
        Wallpaper::instance().clear();
    }

    void cleanupTestCase() { Wallpaper::instance().clear(); }

    void aUniformPictureStaysUniformAndAPointSpreads() {
        QImage flat(64, 48, QImage::Format_ARGB32_Premultiplied);
        flat.fill(QColor(40, 120, 200));
        Wallpaper::boxBlur(flat, 6);

        QCOMPARE(flat.pixelColor(0, 0), QColor(40, 120, 200));
        QCOMPARE(flat.pixelColor(63, 47), QColor(40, 120, 200));
        QCOMPARE(flat.pixelColor(31, 23), QColor(40, 120, 200));

        QImage dot(41, 41, QImage::Format_ARGB32_Premultiplied);
        dot.fill(Qt::black);
        dot.setPixelColor(20, 20, Qt::white);
        Wallpaper::boxBlur(dot, 3);

        // Spread into its neighbours, dimmer in the middle, fading with distance.
        QVERIFY(dot.pixelColor(20, 20).red() < 255);
        QVERIFY(dot.pixelColor(22, 20).red() > 0);
        QVERIFY(dot.pixelColor(20, 20).red() >= dot.pixelColor(23, 20).red());
        QCOMPARE(dot.pixelColor(0, 0).red(), 0);

        QImage untouched = dot;
        Wallpaper::boxBlur(untouched, 0);
        QCOMPARE(untouched, dot);
    }

    void aPictureIsImportedScaledAndRemoved() {
        QTemporaryDir dir;
        QImage big(4000, 2000, QImage::Format_RGB32);
        big.fill(Qt::darkCyan);
        const QString path = dir.filePath(QStringLiteral("big.png"));
        QVERIFY(big.save(path));

        auto& wp = Wallpaper::instance();
        QSignalSpy changed(&wp, &Wallpaper::changed);
        QVERIFY(wp.setImage(path));
        QVERIFY(wp.enabled());
        QCOMPARE(changed.count(), 1);

        // Covers what it is asked to, at the device ratio, from a copy kept at most kStoredEdge wide.
        const QPixmap cover = wp.coverFor(QSize(300, 200), 2.0);
        QCOMPARE(cover.size(), QSize(600, 400));
        QCOMPARE(cover.devicePixelRatio(), 2.0);

        // The panels turn see-through with it, and back without it.
        QCOMPARE(ThemeColors::instance().surfaceOpacity(), wp.opacity() / 100.0);

        // The original can go: what is used is the app's own copy.
        QFile::remove(path);
        QVERIFY(!wp.coverFor(QSize(100, 100), 1.0).isNull());

        wp.clear();
        QVERIFY(!wp.enabled());
        QVERIFY(wp.coverFor(QSize(100, 100), 1.0).isNull());
        QCOMPARE(ThemeColors::instance().surfaceOpacity(), 1.0);
    }

    void aBlurIsMadeAsideAndANewPictureNeverShowsTheOldOnesBlur() {
        QTemporaryDir dir;
        const auto picture = [&dir](const char* name, Qt::GlobalColor colour) {
            QImage image(400, 300, QImage::Format_RGB32);
            image.fill(colour);
            const QString path = dir.filePath(QString::fromLatin1(name));
            return image.save(path) ? path : QString();
        };
        const auto centre = [](Wallpaper& wp) { return wp.coverFor(QSize(40, 30), 1.0).toImage().pixelColor(20, 15); };

        auto& wp = Wallpaper::instance();
        QVERIFY(wp.setImage(picture("red.png", Qt::red)));
        QSignalSpy changed(&wp, &Wallpaper::changed);
        wp.setBlur(20);
        QTRY_VERIFY(changed.count() >= 2);   // the setting, then the blur once it is in
        QVERIFY(centre(wp).red() > 200);

        // At once, before its own blur is in: the new picture, never the red one.
        QVERIFY(wp.setImage(picture("blue.png", Qt::blue)));
        QVERIFY(centre(wp).blue() > 200 && centre(wp).red() < 50);
        QTRY_VERIFY(centre(wp).blue() > 200);

        wp.setBlur(0);
        wp.clear();
    }

    void whatIsNotAPictureIsRefused() {
        QTemporaryDir dir;
        const QString junk = dir.filePath(QStringLiteral("junk.png"));
        QFile f(junk);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("definitely not an image");
        f.close();

        QVERIFY(!Wallpaper::instance().setImage(junk));
        QVERIFY(!Wallpaper::instance().setImage(dir.filePath(QStringLiteral("missing.jpg"))));
        QVERIFY(!Wallpaper::instance().enabled());
    }

    void opacityAndBlurStayInTheirRanges() {
        auto& wp = Wallpaper::instance();

        wp.setOpacity(5);
        QCOMPARE(wp.opacity(), Wallpaper::kMinOpacity);
        wp.setOpacity(500);
        QCOMPARE(wp.opacity(), 100);

        wp.setBlur(-3);
        QCOMPARE(wp.blur(), 0);
        wp.setBlur(1000);
        QCOMPARE(wp.blur(), Wallpaper::kMaxBlur);

        wp.setOpacity(Wallpaper::kDefaultOpacity);
        wp.setBlur(0);
    }

    void themeColoursReadLikeTheStylesheetAndFollowTheOpacity() {
        auto& colors = ThemeColors::instance();
        colors.setPalette({ { "hover-surface", "#242830" }, { "accent", "#80ff0000" } });

        QCOMPARE(colors.color("hover-surface"), QColor(0x24, 0x28, 0x30));
        // Eight digits are #AARRGGBB, the way the stylesheet reads them.
        QCOMPARE(colors.color("accent").alpha(), 0x80);
        QCOMPARE(colors.color("accent").red(), 0xff);

        // A role the palette lacks falls back to the dark default rather than nothing.
        QCOMPARE(colors.color("border"), QColor(0x2a, 0x2e, 0x36));

        colors.setSurfaceOpacity(0.5);
        QCOMPARE(colors.surface("hover-surface").alpha(), 128);
        colors.setSurfaceOpacity(1.0);
        QCOMPARE(colors.surface("hover-surface").alpha(), 255);
    }
};

QTEST_MAIN(TestWallpaper)
#include "tst_wallpaper.moc"
