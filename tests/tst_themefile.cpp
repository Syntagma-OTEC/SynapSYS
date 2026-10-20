/**
 * @file tst_themefile.cpp
 * @brief How a theme file is read: as text, a section at a time, nothing decoded.
 *
 * A theme file can come from anyone; it is meant to be passed around. Read
 * with QSettings, a value such as @Variant(...) would be decoded into an
 * arbitrary Qt type before anything checked it. These check that only the
 * name and the colours come out, as text, and that only strict colours count.
 */

#include <QtTest>
#include <QApplication>

#include "src/theme/ThemeManager.h"

using synapsys::theme::ThemeFile;
using synapsys::theme::ThemeManager;

class TestThemeFile : public QObject {
    Q_OBJECT

private slots:
    void theNameAndTheColoursAreRead() {
        const ThemeFile f = ThemeManager::parseThemeFile(
            "; a comment\n"
            "[Theme]\n"
            "Name = Night Shift\n"
            "Format=1\n"
            "\n"
            "[Colors]\r\n"
            "bg-base=#0f1115\r\n"
            "accent = \"#8c1418\"\n"
            "# another comment\n"
            "[Other]\n"
            "bg-panel=#ffffff\n");

        QCOMPARE(f.name, QStringLiteral("Night Shift"));
        QCOMPARE(f.colors.size(), 2);
        QCOMPARE(f.colors.value("bg-base"), QStringLiteral("#0f1115"));
        QCOMPARE(f.colors.value("accent"), QStringLiteral("#8c1418"));
        QVERIFY(!f.colors.contains("bg-panel"));   // not in [Colors]
    }

    void nothingIsDecoded() {
        const ThemeFile f = ThemeManager::parseThemeFile(
            "[Theme]\n"
            "Name=@Variant(\\0\\0\\0\\x7f\\0\\0\\0\\x18QStandardItemModel)\n"
            "[Colors]\n"
            "bg-base=@Variant(\\0\\0\\0\\x43\\x1\\xff\\xff)\n"
            "accent=@ByteArray(#ff0000)\n"
            "link=#d32f2f\n");

        QVERIFY(f.name.isEmpty());
        QVERIFY(!f.colors.contains("bg-base"));
        QVERIFY(!f.colors.contains("accent"));
        QCOMPARE(f.colors.value("link"), QStringLiteral("#d32f2f"));
    }

    void onlyStrictColoursCount() {
        QVERIFY(ThemeManager::isValidHexColor("#0f1115"));
        QVERIFY(ThemeManager::isValidHexColor("#800f1115"));    // #AARRGGBB
        QVERIFY(!ThemeManager::isValidHexColor("#0f111"));
        QVERIFY(!ThemeManager::isValidHexColor("red"));
        QVERIFY(!ThemeManager::isValidHexColor("#0f1115; background: url(x)"));
        QVERIFY(!ThemeManager::isValidHexColor("@Variant(#0f1115)"));
    }

    void eightDigitsAreAlphaFirstAsQtReadsThem() {
        // The stylesheet and ThemeColors both read #AARRGGBB; so must every
        // other place a palette colour goes.
        const QColor c = QColor::fromString(QStringLiteral("#80ff0000"));
        QCOMPARE(c.alpha(), 0x80);
        QCOMPARE(c.red(), 0xff);
        QCOMPARE(c.green(), 0);
    }

    void aFileTooLargeIsNotRead() {
        QTemporaryDir dir;
        const QString path = dir.filePath("huge.ini");

        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[Theme]\nName=Huge\n[Colors]\nbg-base=#000000\n");
        f.write(QByteArray(ThemeManager::kMaxThemeFileBytes, ';'));
        f.close();
        QVERIFY(f.size() > ThemeManager::kMaxThemeFileBytes);

        const ThemeFile huge = ThemeManager::readThemeFile(path);
        QVERIFY(huge.name.isEmpty());
        QVERIFY(huge.colors.isEmpty());

        // One just under the limit is read.
        const QString fits = dir.filePath("fits.ini");
        QFile g(fits);
        QVERIFY(g.open(QIODevice::WriteOnly));
        g.write("[Theme]\nName=Fits\n[Colors]\nbg-base=#000000\n");
        g.close();

        QCOMPARE(ThemeManager::readThemeFile(fits).name, QStringLiteral("Fits"));
        QVERIFY(ThemeManager::readThemeFile(dir.filePath("missing.ini")).colors.isEmpty());
    }

    // Over a wallpaper the hover colour becomes a tint that makes the same colour over the panel.
    void aHoverTintMakesTheHoverColourOverThePanel() {
        QCOMPARE(ThemeManager::tintBetween(QColor("#16191f"), QColor("#242830")), QString("rgba(255, 255, 255, 19)"));

        // A light theme's hover is darker than its panel: black, not white.
        QVERIFY(ThemeManager::tintBetween(QColor("#ffffff"), QColor("#f0f0f0")).startsWith("rgba(0, 0, 0, "));

        // The same colour needs no tint at all.
        QCOMPARE(ThemeManager::tintBetween(QColor("#16191f"), QColor("#16191f")), QString("rgba(255, 255, 255, 0)"));
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    TestThemeFile t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_themefile.moc"
