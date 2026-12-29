/**
 * @file SecretService.cpp
 * @brief See SecretService.h. The interface: specifications.freedesktop.org/secret-service.
 */
#include "vault/SecretService.h"

#include "vault/KeyText.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QMap>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <optional>

using namespace Qt::StringLiterals;

namespace hub::keyring
{

struct Secret
{
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString type;
};

using Attributes = QMap<QString, QString>;

QDBusArgument& operator<<(QDBusArgument& to, const Secret& secret)
{
    to.beginStructure();
    to << secret.session << secret.parameters << secret.value << secret.type;
    to.endStructure();
    return to;
}

const QDBusArgument& operator>>(const QDBusArgument& from, Secret& secret)
{
    from.beginStructure();
    from >> secret.session >> secret.parameters >> secret.value >> secret.type;
    from.endStructure();
    return from;
}

} // namespace hub::keyring

Q_DECLARE_METATYPE(hub::keyring::Secret)
Q_DECLARE_METATYPE(hub::keyring::Attributes)

namespace hub
{

namespace keyring
{

const QString Service = u"org.freedesktop.secrets"_s;
const QString Root = u"/org/freedesktop/secrets"_s;
const QString ServiceFace = u"org.freedesktop.Secret.Service"_s;
const QString CollectionFace = u"org.freedesktop.Secret.Collection"_s;
const QString ItemFace = u"org.freedesktop.Secret.Item"_s;
const QString PromptFace = u"org.freedesktop.Secret.Prompt"_s;
const QString Daemon = u"org.freedesktop.DBus"_s;
/** What the interface says instead of a path when there is none. */
constexpr QLatin1StringView Nothing { "/" };

/** How often somebody looks whether to go on waiting. */
constexpr int TickMs = 20;
constexpr int LookAgainMs = 250;
/** While the question is open: whether it still can be answered. */
constexpr int StillThereMs = 1000;

QStringList pathsIn(const QVariant& value)
{
    QStringList paths;
    for (const QDBusObjectPath& path : qdbus_cast<QList<QDBusObjectPath>>(value)) { paths.append(path.path()); }
    return paths;
}

bool isAnswer(const QDBusMessage& message) { return message.type() == QDBusMessage::ReplyMessage; }

/** The desktop's own question, for as long as it is open. */
class Question final : public QObject
{
    Q_OBJECT

public:
    std::optional<bool> isDismissed;

signals:
    void answered();

public slots:
    void onCompleted(bool dismissed, const QDBusVariant&)
    {
        isDismissed = dismissed;
        emit answered();
    }
};

/** One connection, and what we ask on it. Whatever it waits for ends with `stop`. */
class Talk
{
public:
    Talk(const std::atomic<bool>& stop, int patienceMs) : m_stop(stop), m_deadline(patienceMs)
    {
        static std::atomic<int> count = 0;
        m_name = u"comms-hub-vault-%1"_s.arg(++count);
        m_bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_name);
        qDBusRegisterMetaType<Secret>();
        qDBusRegisterMetaType<Attributes>();
    }
    ~Talk()
    {
        m_bus = QDBusConnection(QString());
        QDBusConnection::disconnectFromBus(m_name);
    }
    Talk(const Talk&) = delete;
    Talk& operator=(const Talk&) = delete;

    void wait(int patienceMs) { m_deadline = QDeadlineTimer(patienceMs); }
    bool isOver() const { return m_stop || m_deadline.hasExpired(); }

    QDBusMessage call(const QString& path, const QString& face, const QString& method, const QVariantList& arguments = {}, const QString& service = Service)
    {
        QDBusMessage message = QDBusMessage::createMethodCall(service, path, face, method);
        message.setArguments(arguments);
        const QDBusMessage tooLate = QDBusMessage::createError(QDBusError::Timeout, {});
        if (isOver() || !m_bus.isConnected()) { return tooLate; }
        // Its own limit is longer than ours, which can be cut short.
        QDBusPendingCallWatcher answer(m_bus.asyncCall(message, int(std::min<qint64>(m_deadline.remainingTime() + 1000, 1'000'000))));
        QObject::connect(&answer, &QDBusPendingCallWatcher::finished, &m_loop, &QEventLoop::quit);
        return until([&] { return answer.isFinished(); }, m_deadline) ? answer.reply() : tooLate;
    }

    QVariant property(const QString& path, const QString& face, const QString& name)
    {
        const QDBusMessage answer = call(path, u"org.freedesktop.DBus.Properties"_s, u"Get"_s, { face, name });
        return isAnswer(answer) ? answer.arguments().value(0).value<QDBusVariant>().variant() : QVariant();
    }

    /** The connection that has this name now. Never starts a program. Empty: nobody, or the bus has not said. */
    QString ownerOf(const QString& name)
    {
        const QDBusMessage answer = call(u"/org/freedesktop/DBus"_s, Daemon, u"GetNameOwner"_s, { name }, Daemon);
        return isAnswer(answer) ? answer.arguments().value(0).toString() : QString();
    }
    /** Another one has the name by now, or nobody. */
    bool isGone(const QString& owner)
    {
        const QDBusMessage answer = call(u"/org/freedesktop/DBus"_s, Daemon, u"GetNameOwner"_s, { Service }, Daemon);
        return isAnswer(answer) ? answer.arguments().value(0).toString() != owner : answer.errorName() == "org.freedesktop.DBus.Error.NameHasNoOwner"_L1;
    }

    /** Of the keyring that answers now. No bus uses the same number twice, and every bus has an id of its own. */
    QString instance()
    {
        const QDBusMessage bus = call(u"/org/freedesktop/DBus"_s, Daemon, u"GetId"_s, {}, Daemon);
        const QString owner = ownerOf(Service);
        return isAnswer(bus) && !owner.isEmpty() ? bus.arguments().value(0).toString() + owner : QString();
    }

    /** False: no keyring, or a silent one. */
    bool open()
    {
        const QDBusMessage answer = call(Root, ServiceFace, u"OpenSession"_s, { u"plain"_s, QVariant::fromValue(QDBusVariant(QString())) });
        m_session = answer.arguments().value(1).value<QDBusObjectPath>();
        return isAnswer(answer) && !m_session.path().isEmpty();
    }
    /** For a keyring that may be on its way. */
    bool openOncePresent()
    {
        while (!open())
        {
            if (isOver() || !m_bus.isConnected()) { return false; }
            until([] { return false; }, QDeadlineTimer(LookAgainMs));
        }
        return true;
    }

    /** Where new secrets go. Empty: nowhere, or only until the user signs out. */
    QString defaultCollection()
    {
        const auto named = [&](const QString& alias)
        { return call(Root, ServiceFace, u"ReadAlias"_s, { alias }).arguments().value(0).value<QDBusObjectPath>().path(); };
        const QString path = named(u"default"_s);
        return path.isEmpty() || path == Nothing || path == named(u"session"_s) || path.endsWith("/session"_L1) ? QString() : path;
    }

    /** Not set: it does not say. */
    std::optional<bool> isLocked(const QString& collection)
    {
        if (collection.isEmpty()) { return std::nullopt; }
        const QVariant locked = property(collection, CollectionFace, u"Locked"_s);
        return locked.typeId() == QMetaType::Bool ? std::optional(locked.toBool()) : std::nullopt;
    }

    /** Open, or to be opened without a question: KWallet calls a wallet locked that is open, until somebody has asked for it. */
    bool isOpenNow(const QString& collection, int patienceMs)
    {
        const std::optional<bool> locked = isLocked(collection);
        if (locked != true) { return locked.has_value(); }
        const QString wallet = property(collection, CollectionFace, u"Label"_s).toString();
        const auto isOpenAt = [&](const QString& path)
        {
            const QDBusMessage answer = call(path, u"org.kde.KWallet"_s, u"isOpen"_s, { wallet });
            return isAnswer(answer) && answer.arguments().value(0).toBool();
        };
        const QStringList paths { u"/ksecretd"_s, u"/modules/kwalletd6"_s, u"/modules/kwalletd5"_s };
        return std::ranges::any_of(paths, isOpenAt) && !asksForEveryProgram() && unlock(collection, collection, patienceMs) == KeyAnswer::Here;
    }

    struct Found
    {
        bool isAnswer = false;
        QStringList open;
        QStringList locked;
    };
    Found find(const QString& vault)
    {
        const QDBusMessage answer = call(Root, ServiceFace, u"SearchItems"_s, { QVariant::fromValue(attributes(vault)) });
        return { isAnswer(answer), pathsIn(answer.arguments().value(0)), pathsIn(answer.arguments().value(1)) };
    }

    /** Whether one of these holds a key that fits. */
    KeyAnswer read(const QStringList& items, const KeyCheck& fits, SecretKey& key, QString& where)
    {
        KeyAnswer result = KeyAnswer::NotThere;
        for (const QString& item : items)
        {
            const QDBusMessage answer = call(item, ItemFace, u"GetSecret"_s, { QVariant::fromValue(m_session) });
            if (!isAnswer(answer)) { return KeyAnswer::NoAnswer; }
            const Secret secret = qdbus_cast<Secret>(answer.arguments().value(0));
            const std::optional<SecretKey> found = keyFrom(secret.value);
            wipe(const_cast<char*>(secret.value.constData()), std::size_t(secret.value.size()));
            if (found && fits(*found))
            {
                key = *found;
                where = item;
                return KeyAnswer::Here;
            }
            result = KeyAnswer::Wrong;
        }
        return result;
    }

    bool create(const QString& collection, const QString& vault, const SecretKey& key)
    {
        const QVariantMap properties { { ItemFace + ".Label"_L1, u"Comms Hub: key of your apps' data"_s },
                                       { ItemFace + ".Attributes"_L1, QVariant::fromValue(attributes(vault)) } };
        const SecretBytes text = textOf(key);
        const QByteArray value(text.data(), qsizetype(text.size()));
        const QDBusMessage answer = call(collection, CollectionFace, u"CreateItem"_s,
                                         { properties, QVariant::fromValue(Secret { m_session, {}, value, u"text/plain"_s }), true });
        wipe(const_cast<char*>(value.constData()), std::size_t(value.size()));
        return isAnswer(answer) && !isQuestion(answer.arguments().value(1));
    }

    /** Without a question. */
    bool remove(const QString& item)
    {
        const QDBusMessage answer = call(item, ItemFace, u"Delete"_s);
        return isAnswer(answer) && !isQuestion(answer.arguments().value(0));
    }

    /** With one, if it has to be. */
    KeyAnswer unlock(const QString& path, const QString& collection, int patienceMs, const std::function<void(bool)>& onQuestion = {})
    {
        const QString owner = ownerOf(Service);
        const QDBusMessage answer = call(Root, ServiceFace, u"Unlock"_s, { QVariant::fromValue(QList { QDBusObjectPath(path) }) });
        if (!isAnswer(answer)) { return KeyAnswer::NoAnswer; }
        const QString prompt = answer.arguments().value(1).value<QDBusObjectPath>().path();
        if (prompt.isEmpty() || prompt == Nothing) { return KeyAnswer::Here; }

        wait(patienceMs);
        const QDeadlineTimer whole = m_deadline;
        Question question;
        QObject::connect(&question, &Question::answered, &m_loop, &QEventLoop::quit);
        m_bus.connect(Service, prompt, PromptFace, u"Completed"_s, &question, SLOT(onCompleted(bool,QDBusVariant)));
        QDBusMessage ask = QDBusMessage::createMethodCall(Service, prompt, PromptFace, u"Prompt"_s);
        ask.setArguments({ QString() });
        // Some answer at once and some only when the user has, so its answer says nothing.
        const QDBusPendingCall asked = m_bus.asyncCall(ask, patienceMs);
        if (onQuestion) { onQuestion(true); }
        const auto closed = qScopeGuard([&] { if (onQuestion) { onQuestion(false); } });
        for (;;)
        {
            if (until([&] { return question.isDismissed.has_value(); }, QDeadlineTimer(StillThereMs))) { break; }
            if (m_stop) { return KeyAnswer::NoAnswer; }
            if (whole.hasExpired())
            {
                m_deadline = QDeadlineTimer(StillThereMs);
                call(prompt, PromptFace, u"Dismiss"_s);
                return KeyAnswer::NoAnswer;
            }
            // The word that it was answered may get lost, and the keyring may end or be opened by somebody else.
            m_deadline = QDeadlineTimer(StillThereMs);
            const bool hasEnded = isGone(owner);
            const bool isOpen = !hasEnded && isLocked(collection) == false;
            m_deadline = whole;
            if (hasEnded) { return KeyAnswer::NoAnswer; }
            if (isOpen) { return KeyAnswer::Here; }
        }
        return *question.isDismissed ? KeyAnswer::Refused : KeyAnswer::Here;
    }

    /** Whether anything in this keyring is closed now, so that not finding something means nothing. */
    bool isAnyLocked()
    {
        const QVariant all = property(Root, ServiceFace, u"Collections"_s);
        if (!all.isValid()) { return true; }
        const QStringList collections = pathsIn(all);
        return collections.isEmpty() || std::ranges::any_of(collections, [&](const QString& path) { return isLocked(path) != false; });
    }

    /** For the words that name it. */
    QString kind()
    {
        const QString owner = ownerOf(Service);
        if (owner.isEmpty()) { return u"other"_s; }
        if (ownerOf(u"org.gnome.keyring"_s) == owner) { return u"gnome"_s; }
        for (const QString& name : { u"org.kde.secretservicecompat"_s, u"org.kde.ksecretd"_s, u"org.kde.kwalletd6"_s, u"org.kde.kwalletd5"_s })
        {
            if (ownerOf(name) == owner) { return u"kwallet"_s; }
        }
        return u"other"_s;
    }

private:
    /** What the user can choose for wallets that are open. */
    static bool asksForEveryProgram()
    {
        QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/kwalletrc"_L1);
        return file.open(QIODevice::ReadOnly) && file.read(64 * 1024).contains("Prompt on Open=true");
    }

    static Attributes attributes(const QString& vault)
    {
        return { { u"application"_s, u"com.garyyang.commshub.native"_s }, { u"vault"_s, vault } };
    }

    /** The answer is that the user would have to be asked. That is given up at once. */
    bool isQuestion(const QVariant& value)
    {
        const QString prompt = value.value<QDBusObjectPath>().path();
        if (prompt.isEmpty() || prompt == Nothing) { return false; }
        call(prompt, PromptFace, u"Dismiss"_s);
        return true;
    }

    bool until(const std::function<bool()>& isDone, QDeadlineTimer deadline)
    {
        QTimer tick;
        QObject::connect(&tick, &QTimer::timeout, &m_loop, &QEventLoop::quit);
        tick.start(TickMs);
        while (!isDone())
        {
            if (m_stop || deadline.hasExpired()) { return false; }
            m_loop.exec();
        }
        return true;
    }

    const std::atomic<bool>& m_stop;
    QDeadlineTimer m_deadline;
    QString m_name;
    QDBusConnection m_bus { QString() };
    QDBusObjectPath m_session;
    QEventLoop m_loop;
};

/** GNOME writes a keyring that has no password as a text. Of that one file only the first letters are read. */
bool isOpenOnDisk(const QString& item)
{
    // …/collection/<name>/<number>. In the name, "_" and two digits stand for a letter that a path may not have.
    const QString name = item.section(u'/', -2, -2);
    QByteArray plain = name.toLatin1();
    plain.replace('%', "%25").replace('_', '%');
    QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/keyrings/"_L1
               + QString::fromUtf8(QByteArray::fromPercentEncoding(plain)) + ".keyring"_L1);
    constexpr QByteArrayView Beginning = "[keyring]";
    return !name.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Unbuffered) && file.read(Beginning.size()) == Beginning;
}

} // namespace keyring

using keyring::Talk;

bool SecretService::keep(const QString& vault, SecretKey& key, QJsonObject& unlock)
{
    QString instance;
    QString kind;
    {
        Talk talk(m_stop, m_patience.quickMs);
        const QString collection = talk.open() ? talk.defaultCollection() : QString();
        if (collection.isEmpty() || !talk.isOpenNow(collection, m_patience.quickMs)) { return false; }
        instance = talk.instance();
        kind = talk.kind();
        if (instance.isEmpty() || !talk.create(collection, vault, key)) { return false; }
    }
    // Over a new connection. Some say yes to everything.
    const Look now = look(vault, [&](const SecretKey& found) { return found == key; });
    if (now.answer != KeyAnswer::Here || now.instance != instance)
    {
        forget(vault, {});
        return false;
    }
    unlock = { { "by"_L1, "keyring"_L1 }, { "service"_L1, kind }, { "instance"_L1, instance } };
    return true;
}

SecretService::Look SecretService::look(const QString& vault, const KeyCheck& fits)
{
    Talk talk(m_stop, m_patience.quickMs);
    if (!talk.open()) { return {}; }
    Look result { KeyAnswer::NoAnswer, talk.instance() };
    talk.isOpenNow(talk.defaultCollection(), m_patience.quickMs);
    const Talk::Found found = talk.find(vault);
    if (!found.isAnswer) { return result; }
    SecretKey key;
    QString where;
    result.answer = talk.read(found.open, fits, key, where);
    if (result.answer == KeyAnswer::Here) { m_hasNoPassword = keyring::isOpenOnDisk(where); }
    else if (!found.locked.isEmpty() || talk.isAnyLocked()) { result.answer = KeyAnswer::NoAnswer; }
    return result;
}

KeyAnswer SecretService::fetch(const QString& vault, const QJsonObject&, const KeyCheck& fits, SecretKey& key)
{
    Talk talk(m_stop, m_patience.appearMs);
    if (!talk.openOncePresent()) { return KeyAnswer::NoAnswer; }
    for (bool asked = false;; asked = true)
    {
        const Talk::Found found = talk.find(vault);
        if (!found.isAnswer) { return KeyAnswer::NoAnswer; }
        QString where;
        const KeyAnswer answer = talk.read(found.open, fits, key, where);
        if (answer == KeyAnswer::Here) { m_hasNoPassword = keyring::isOpenOnDisk(where); }
        if (answer == KeyAnswer::Here || answer == KeyAnswer::NoAnswer) { return answer; }
        if (asked) { return answer; }

        // A closed keyring does not always say what is in it.
        const QString item = found.locked.value(0);
        const QString collection = item.isEmpty() ? talk.defaultCollection() : item.section(u'/', 0, -2);
        if (item.isEmpty() && (collection.isEmpty() || talk.isLocked(collection) == false)) { return answer; }
        const KeyAnswer opened = talk.unlock(item.isEmpty() ? collection : item, collection, m_patience.questionMs, m_patience.onQuestion);
        if (opened != KeyAnswer::Here) { return opened; }
        talk.wait(m_patience.appearMs);
    }
}

bool SecretService::forget(const QString& vault, const QJsonObject&)
{
    Talk talk(m_stop, m_patience.quickMs);
    if (!talk.open()) { return false; }
    talk.isOpenNow(talk.defaultCollection(), m_patience.quickMs);
    const Talk::Found found = talk.find(vault);
    for (const QString& item : found.open) { talk.remove(item); }
    const Talk::Found left = talk.find(vault);
    return left.isAnswer && left.open.isEmpty() && left.locked.isEmpty() && !talk.isAnyLocked();
}

} // namespace hub

#include "SecretService.moc"
