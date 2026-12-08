/**
 * @file tst_calendarsources.cpp
 * @brief My calendar never gets a socket: its source and the one calendar controller send nothing; only the channel source does.
 * @author SashexSRB
 */
#include <QtTest>
#include <QFile>
#include <QRegularExpression>

class TestCalendarSources : public QObject {
    Q_OBJECT

    static QString read(const QString& path) {
        QFile f(QStringLiteral(SYNAPSYS_CLIENT_SOURCE_DIR) + QStringLiteral("/src/controllers/") + path);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    }

private slots:
    void myCalendarSendsNothing() {
        static const QRegularExpression sends(QStringLiteral("SocketManager|sendSecureRequest|\\bsend\\(|Magic::|context_\\."));
        for (const char* file : { "personal/MyCalendarSource.h", "personal/MyCalendarSource.cpp", "calendar/CalendarController.h",
                                  "calendar/CalendarController.cpp", "sources/CalendarSource.h" }) {
            const QString text = read(QLatin1String(file));
            QVERIFY2(!text.isEmpty(), file);
            const QRegularExpressionMatch m = sends.match(text);
            QVERIFY2(!m.hasMatch(), qPrintable(QLatin1String(file) + QStringLiteral(" reaches a socket: ") + m.captured()));
        }
    }

    void onlyTheChannelSourceAsksTheServer() {
        QVERIFY(read(QStringLiteral("channels/ChannelCalendarSource.cpp")).contains(QStringLiteral("context_.send(Magic::EventList")));
    }
};

QTEST_GUILESS_MAIN(TestCalendarSources)
#include "tst_calendarsources.moc"
