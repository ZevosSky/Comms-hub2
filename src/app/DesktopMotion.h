/**
 * @file DesktopMotion.h
 * @brief Asks a Linux desktop whether things may move, and tells motion::setReduced(). Windows and newer versions of Qt answer there themselves.
 */
#pragma once

#include <QObject>

class QDBusVariant;

namespace hub
{

class DesktopMotion : public QObject
{
    Q_OBJECT

public:
    explicit DesktopMotion(QObject* parent = nullptr);

private slots:
    void onChanged(const QString& group, const QString& key, const QDBusVariant& value);

private:
    void take(const QString& key, const QVariant& value);

    bool m_reduced = false;     ///< The setting made for this.
    bool m_still = false;       ///< GNOME's switch for all animations.
};

} // namespace hub
