/**
 * @file PretendKeyring.h
 * @brief A keyring as the desktops have one (org.freedesktop.secrets), on the test's own bus, that does whatever a test wants.
 *
 * It lives in the thread that makes it, which has to run its event loop while somebody else asks. What it keeps "on the disk"
 * outlives restart(), like the file of a real one.
 */
#pragma once

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QMap>
#include <QStringList>
#include <QTimer>

#include <functional>

namespace pretend
{

using Attributes = QMap<QString, QString>;

struct Secret
{
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString type;
};

inline QDBusArgument& operator<<(QDBusArgument& to, const Secret& secret)
{
    to.beginStructure();
    to << secret.session << secret.parameters << secret.value << secret.type;
    to.endStructure();
    return to;
}

inline const QDBusArgument& operator>>(const QDBusArgument& from, Secret& secret)
{
    from.beginStructure();
    from >> secret.session >> secret.parameters >> secret.value >> secret.type;
    from.endStructure();
    return from;
}

} // namespace pretend

Q_DECLARE_METATYPE(pretend::Secret)
Q_DECLARE_METATYPE(pretend::Attributes)

class PretendKeyring final : public QDBusVirtualObject
{
public:
    enum class User { Opens, Refuses, SaysNothing, OpensButNoWordComes };

    struct Item
    {
        pretend::Attributes attributes;
        QByteArray value;
        QString label;
    };

    // What it has. The names of the collections are paths below /org/freedesktop/secrets/collection/.
    QMap<QString, Item> items;                              ///< By "<collection>/<number>".
    QMap<QString, bool> collections { { "login", false } }; ///< Whether each is locked.
    QString standard = "login";                             ///< Empty: there is no default collection.

    // How it behaves.
    User user = User::SaysNothing;
    bool forgetsAtOnce = false;                             ///< Says that it has kept a secret, and has not.
    bool forgetsWhenItEnds = false;
    bool garbles = false;
    bool asksBeforeKeeping = false;
    bool isWallet = false;                                  ///< KDE's. It calls everything locked until that has been asked for,
    bool isWalletOpen = true;                               ///< also when it is open and nobody has to be asked.
    bool hidesWhatIsLocked = false;                         ///< Does not say that it has something in a locked collection.
    QString silentAt;                                       ///< From this method on there is no answer. "*": from the first one on.
    QString endsAt;                                         ///< The same, and it is gone from the bus.
    std::function<void(const QString&)> onCall;

    // What has happened.
    QStringList calls;
    int questions = 0;                                      ///< Windows that the user has seen.

    explicit PretendKeyring(bool starts = true)
    {
        qDBusRegisterMetaType<pretend::Secret>();
        qDBusRegisterMetaType<pretend::Attributes>();
        if (starts) { start(); }
    }
    ~PretendKeyring() override { end(); }

    void start()
    {
        static int number = 0;
        m_name = QStringLiteral("pretended-keyring-%1").arg(++number);
        m_isSilent = false;
        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_name);
        bus.registerVirtualObject("/org/freedesktop/secrets", this, QDBusConnection::SubPath);
        if (isWallet) { bus.registerVirtualObject("/ksecretd", this); }
        const QString own = isWallet ? "org.kde.secretservicecompat" : "org.gnome.keyring";
        if (!bus.registerService("org.freedesktop.secrets") || !bus.registerService(own)) { qFatal("The name is taken"); }
        if (isWallet) { lock(); }
    }
    void end()
    {
        if (m_name.isEmpty()) { return; }
        QDBusConnection bus(m_name);
        bus.unregisterObject("/org/freedesktop/secrets", QDBusConnection::UnregisterTree);
        bus.unregisterObject("/ksecretd");
        // The bus hears of the end below only when Qt's own thread comes to it, and until then nobody else gets the names.
        for (const char* name : { "org.freedesktop.secrets", "org.gnome.keyring", "org.kde.secretservicecompat" }) { bus.unregisterService(name); }
        QDBusConnection::disconnectFromBus(m_name);
        m_name.clear();
        if (forgetsWhenItEnds) { items.clear(); }
    }
    /** As after signing out and in again. */
    void restart()
    {
        end();
        start();
    }
    void lock()
    {
        for (bool& isLocked : collections) { isLocked = true; }
    }

    QString introspect(const QString&) const override { return {}; }

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& on) override
    {
        const QString method = message.member();
        const QVariantList in = message.arguments();
        const QString path = message.path();
        const QString below = path.mid(QStringLiteral("/org/freedesktop/secrets/collection/").size());
        calls.append(method);
        if (onCall) { onCall(method); }
        if (method == endsAt || endsAt == "*")
        {
            // Not from inside its own call.
            message.setDelayedReply(true);
            QTimer::singleShot(0, this, [this] { end(); });
            return true;
        }
        if (method == silentAt || silentAt == "*") { m_isSilent = true; }
        message.setDelayedReply(true);
        if (m_isSilent) { return true; }
        const auto answer = [&](const QVariantList& out) { on.send(message.createReply(out)); };

        if (method == "OpenSession")
        {
            if (in.value(0).toString() != "plain") { on.send(message.createErrorReply(QDBusError::NotSupported, "only plain")); }
            else { answer({ QVariant::fromValue(QDBusVariant(QString())), object("session/1") }); }
        }
        else if (method == "ReadAlias")
        {
            const QString alias = in.value(0).toString();
            const QString name = alias == "default" ? standard : alias == "session" ? alias : QString();
            answer({ name.isEmpty() ? QVariant::fromValue(QDBusObjectPath("/")) : object("collection/" + name) });
        }
        else if (method == "Get" && in.value(1).toString() == "Collections")
        {
            QList<QDBusObjectPath> all;
            for (auto one = collections.cbegin(); one != collections.cend(); ++one) { all.append(object("collection/" + one.key()).value<QDBusObjectPath>()); }
            answer({ QVariant::fromValue(QDBusVariant(QVariant::fromValue(all))) });
        }
        else if (method == "Get" && in.value(1).toString() == "Locked") { answer({ QVariant::fromValue(QDBusVariant(collections.value(below, true))) }); }
        else if (method == "Get" && in.value(1).toString() == "Label") { answer({ QVariant::fromValue(QDBusVariant(below)) }); }
        else if (method == "isOpen" && isWallet) { answer({ isWalletOpen && collections.contains(in.value(0).toString()) }); }
        else if (method == "SearchItems")
        {
            const auto wanted = qdbus_cast<pretend::Attributes>(in.value(0));
            QList<QDBusObjectPath> open;
            QList<QDBusObjectPath> locked;
            for (auto item = items.cbegin(); item != items.cend(); ++item)
            {
                const bool isLocked = collections.value(item.key().section('/', 0, 0));
                if (item->attributes != wanted || (isLocked && hidesWhatIsLocked)) { continue; }
                (isLocked ? locked : open).append(object("collection/" + item.key()).value<QDBusObjectPath>());
            }
            answer({ QVariant::fromValue(open), QVariant::fromValue(locked) });
        }
        else if (method == "GetSecret")
        {
            const QByteArray value = garbles ? QByteArray(64, '0') : items.value(below).value;
            answer({ QVariant::fromValue(pretend::Secret { in.value(0).value<QDBusObjectPath>(), {}, value, "text/plain" }) });
        }
        else if (method == "CreateItem")
        {
            if (collections.value(below, true)) { on.send(message.createErrorReply("org.freedesktop.Secret.Error.IsLocked", "locked")); return true; }
            if (asksBeforeKeeping) { answer({ QVariant::fromValue(QDBusObjectPath("/")), object("prompt/1") }); return true; }
            const auto properties = qdbus_cast<QVariantMap>(in.value(0));
            const Item item { qdbus_cast<pretend::Attributes>(properties.value("org.freedesktop.Secret.Item.Attributes")),
                              qdbus_cast<pretend::Secret>(in.value(1)).value, properties.value("org.freedesktop.Secret.Item.Label").toString() };
            QString place = below + '/' + QString::number(++m_lastItem);
            for (auto old = items.cbegin(); old != items.cend(); ++old)
            {
                if (in.value(2).toBool() && old->attributes == item.attributes && old.key().startsWith(below + '/')) { place = old.key(); break; }
            }
            if (!forgetsAtOnce) { items.insert(place, item); }
            answer({ object("collection/" + place), QVariant::fromValue(QDBusObjectPath("/")) });
        }
        else if (method == "Delete")
        {
            items.remove(below);
            answer({ QVariant::fromValue(QDBusObjectPath("/")) });
        }
        else if (method == "Unlock") { answer({ QVariant::fromValue(QList<QDBusObjectPath>()), object("prompt/1") }); }
        else if (method == "Prompt")
        {
            const bool isOpen = isWallet && isWalletOpen;
            const User does = isOpen ? User::Opens : user;
            questions += isOpen ? 0 : 1;
            answer({});
            if (does == User::Opens || does == User::OpensButNoWordComes)
            {
                isWalletOpen = true;
                for (bool& isLocked : collections) { isLocked = false; }
            }
            if (does != User::Opens && does != User::Refuses) { return true; }
            QDBusMessage word = QDBusMessage::createSignal(path, "org.freedesktop.Secret.Prompt", "Completed");
            word.setArguments({ does == User::Refuses, QVariant::fromValue(QDBusVariant(QString())) });
            on.send(word);
        }
        else if (method == "Dismiss") { answer({}); }
        else { on.send(message.createErrorReply(QDBusError::UnknownMethod, method)); }
        return true;
    }

private:
    static QVariant object(const QString& below) { return QVariant::fromValue(QDBusObjectPath("/org/freedesktop/secrets/" + below)); }

    QString m_name;
    int m_lastItem = 0;
    bool m_isSilent = false;
};
