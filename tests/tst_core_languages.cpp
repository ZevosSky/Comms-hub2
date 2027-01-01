/**
 * @file tst_core_languages.cpp
 * @brief Which languages web sites are told.
 */
#include "core/Languages.h"

#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTest>

using namespace hub;
using namespace Qt::StringLiterals;

class LanguagesTest : public QObject
{
    Q_OBJECT

private slots:
    /** The left side is what Qt 6.10 and 6.12 have on Linux for LANG, or for LANGUAGE where more than one is given. */
    void asSitesKnowThem_data()
    {
        QTest::addColumn<QString>("system");
        QTest::addColumn<QString>("told");
        // What Chrome 159 says on the same system.
        QTest::newRow("en_US") << u"en-Latn-US,en-US,en-Latn,en"_s << u"en-US,en"_s;
        QTest::newRow("en_GB") << u"en-Latn-GB,en-GB,en-Latn,en"_s << u"en-GB,en-US,en"_s;
        QTest::newRow("en_GB:en") << u"en-Latn-GB,en-GB,en-Latn-US,en-US,en-Latn,en"_s << u"en-GB,en-US,en"_s;
        QTest::newRow("C, POSIX or nothing") << u"C"_s << u"en-US,en"_s;
        QTest::newRow("de_DE") << u"de-Latn-DE,de-DE,de-Latn,de"_s << u"de-DE,de,en-US,en"_s;
        QTest::newRow("pt_BR") << u"pt-Latn-BR,pt-BR,pt-Latn,pt"_s << u"pt-BR,pt,en-US,en"_s;
        QTest::newRow("ko_KR") << u"ko-Kore-KR,ko-KR,ko-Kore,ko"_s << u"ko-KR,ko,en-US,en"_s;
        QTest::newRow("zh_TW") << u"zh-Hant-TW,zh-TW,zh-Hant,zh"_s << u"zh-TW,zh,en-US,en"_s;
        QTest::newRow("sr_RS, also @latin") << u"sr-Cyrl-RS,sr-RS,sr-Cyrl,sr"_s << u"sr-RS,sr,en-US,en"_s;
        // Chrome leaves out the region, the English or the language itself, or takes the region that its own translation is for.
        QTest::newRow("ja_JP") << u"ja-Jpan-JP,ja-JP,ja-Jpan,ja"_s << u"ja-JP,ja,en-US,en"_s;
        QTest::newRow("zh_CN") << u"zh-Hans-CN,zh-CN,zh-Hans,zh"_s << u"zh-CN,zh,en-US,en"_s;
        QTest::newRow("zh_SG") << u"zh-Hans-SG,zh-SG,zh-Hans,zh"_s << u"zh-SG,zh,en-US,en"_s;
        QTest::newRow("de_AT") << u"de-Latn-AT,de-AT,de-Latn,de"_s << u"de-AT,de,en-US,en"_s;
        QTest::newRow("es_419") << u"es-Latn-419,es-419,es-Latn,es"_s << u"es-419,es,en-US,en"_s;
        QTest::newRow("uz_UZ") << u"uz-Latn-UZ,uz-UZ,uz-Latn,uz"_s << u"uz-UZ,uz,en-US,en"_s;
        QTest::newRow("az_AZ") << u"az-Latn-AZ,az-AZ,az-Latn,az"_s << u"az-AZ,az,en-US,en"_s;
        QTest::newRow("pa_IN") << u"pa-Guru-IN,pa-IN,pa-Guru,pa"_s << u"pa-IN,pa,en-US,en"_s;
        QTest::newRow("nb_NO") << u"nb-Latn-NO,nb-NO,nb-Latn,nb"_s << u"nb-NO,nb,no,en-US,en"_s;
        // "zh" alone is the simplified writing.
        QTest::newRow("zh_HK") << u"zh-Hant-HK,zh-HK,zh-Hant,zh"_s << u"zh-HK,zh-TW,zh,en-US,en"_s;
        // The writing is not the one that the rest would mean.
        QTest::newRow("sr_ME") << u"sr-Latn-ME,sr-ME,sr-Latn,sr"_s << u"sr-ME,sr-Latn,sr,en-US,en"_s;
        QTest::newRow("Serbian, latin") << u"sr-Latn-RS,sr-Latn,sr"_s << u"sr-Latn-RS,sr-Latn,sr,en-US,en"_s;
        QTest::newRow("Uzbek, cyrillic") << u"uz-Cyrl-UZ,uz-Cyrl,uz"_s << u"uz-Cyrl-UZ,uz-Cyrl,uz,en-US,en"_s;
        QTest::newRow("pa_PK") << u"pa-Arab-PK,pa-PK,pa-Arab,pa"_s << u"pa-PK,pa-Arab,pa,en-US,en"_s;
        // More than one.
        QTest::newRow("de_AT:fr_FR:en_US") << u"de-Latn-AT,de-AT,de-Latn,de,fr-Latn-FR,fr-FR,fr-Latn,fr,en-Latn-US,en-US,en-Latn,en"_s
                                           << u"de-AT,de,fr-FR,fr,en-US,en"_s;
        QTest::newRow("en_US:de_DE") << u"en-Latn-US,en-US,en-Latn,en,de-Latn-DE,de-DE,de-Latn,de"_s << u"en-US,en,de-DE,de"_s;
        QTest::newRow("de_DE:en_GB") << u"de-Latn-DE,de-DE,de-Latn,de,en-Latn-GB,en-GB,en-Latn,en"_s << u"de-DE,de,en-GB,en-US,en"_s;
        QTest::newRow("too many: English stays") << u"it-IT,it,fr-FR,fr,es-ES,es,pt-PT,pt,nl-NL,nl,pl-PL,pl"_s
                                                 << u"it-IT,it,fr-FR,fr,es-ES,es,pt-PT,pt,en-US,en"_s;
        // What Qt makes of names that it does not know, or that lack a region.
        QTest::newRow("no_NO") << u"no-NO,nb-Latn-NO,nb-Latn,nb,no"_s << u"no-NO,nb-NO,nb,no,en-US,en"_s;
        QTest::newRow("nan_TW") << u"nan-TW,C,nan"_s << u"nan-TW,nan,en-US,en"_s;
        QTest::newRow("tok.UTF-8") << u"tok-UTF,tok"_s << u"tok,en-US,en"_s;
        QTest::newRow("no list") << QString() << u"en-US,en"_s;
        QTest::newRow("nonsense") << u"de-DE\r\nX: y,de;q=1,en US,en-us, fr"_s << u"en-US,en"_s;
        QTest::newRow("the end of a line") << u"de-DE\n,sr-Latn-RS\n"_s << u"de-DE,sr-Latn-RS,en-US,en"_s;
    }

    void asSitesKnowThem()
    {
        QFETCH(QString, system);
        const QStringList told = languagesForSites(system.split(u','));
        QTEST(told.join(u','), "told");
    }

    /** Of every language that Qt knows. */
    void namesTheWritingOnlyWhereItMatters()
    {
        const QRegularExpression named(u"^([a-z]+)-([A-Z][a-z]{3})(-.*)?$"_s);
        int checked = 0;
        for (const QLocale& locale : QLocale::matchingLocales(QLocale::AnyLanguage, QLocale::AnyScript, QLocale::AnyTerritory))
        {
            const QStringList system = locale.uiLanguages(QLocale::TagSeparator::Dash);
            const QStringList told = languagesForSites(system);
            const QByteArray both = (system.join(u',') + " -> "_L1 + told.join(u',')).toUtf8();
            QVERIFY2(told.contains(u"en-US"_s) && told.contains(u"en"_s), both);
            for (const QString& language : told)
            {
                const QRegularExpressionMatch parts = named.match(language);
                if (!parts.hasMatch()) { continue; }
                QVERIFY2(QLocale(parts.captured(1) + parts.captured(3)).script() != locale.script(), both);
                QVERIFY2(parts.capturedView(1) != "zh"_L1, both);
            }
            ++checked;
        }
        QVERIFY(checked > 500);
    }

    void headerSaysWhichIsWantedMost()
    {
        QCOMPARE(acceptLanguage({ u"en-US"_s, u"en"_s }), u"en-US,en;q=0.9"_s);
        QCOMPARE(acceptLanguage({ u"de-AT"_s, u"de"_s, u"en-US"_s, u"en"_s }), u"de-AT,de;q=0.9,en-US;q=0.8,en;q=0.7"_s);
        const QStringList all = acceptLanguage(languagesForSites({ u"it"_s, u"fr"_s, u"es"_s, u"pt"_s, u"nl"_s, u"pl"_s, u"cs"_s, u"sk"_s, u"da"_s })).split(u',');
        QCOMPARE(all.size(), 10);
        QCOMPARE(all.constLast(), u"en;q=0.1"_s);
    }
};

QTEST_GUILESS_MAIN(LanguagesTest)
#include "tst_core_languages.moc"
