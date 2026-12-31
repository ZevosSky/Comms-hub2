/**
 * @file ProfilesToDelete.cpp
 * @brief See ProfilesToDelete.h.
 */
#include "engine/common/ProfilesToDelete.h"

#include <QFile>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSaveFile>

#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace hub
{

namespace
{

Q_LOGGING_CATEGORY(signIns, "hub.signins", QtInfoMsg)

constexpr qint64 MaxBytes = 64 * 1024;
constexpr auto Pause = 500ms; // A virus scanner has the file for less.

} // namespace

ProfilesToDelete::ProfilesToDelete(const QString& file)
    : m_file(file)
{
    m_again.setSingleShot(true);
    m_again.setInterval(Pause);
    QObject::connect(&m_again, &QTimer::timeout, &m_again, [this] { save(); });

    QFile saved(m_file);
    if (!saved.open(QIODevice::ReadOnly)) { return; }
    // Only names profileNameFor() can have made.
    static const QRegularExpression ours(u"^(?:app-[a-z0-9_-]{1,50}|id\\.[0-9a-f]{50})$"_s, QRegularExpression::MultilineOption);
    for (auto it = ours.globalMatch(QString::fromLatin1(saved.read(MaxBytes))); it.hasNext();) { m_names.append(it.next().captured()); }
}

ProfilesToDelete::~ProfilesToDelete()
{
    if (m_again.isActive()) { static_cast<void>(write()); }
}

void ProfilesToDelete::add(const QString& name)
{
    if (!m_names.contains(name)) { m_names.append(name); }
    save();
}

void ProfilesToDelete::remove(const QString& name)
{
    if (m_names.removeAll(name) > 0) { save(); }
}

void ProfilesToDelete::save()
{
    if (write()) { m_again.stop(); return; }
    qCDebug(signIns) << "The list of the profiles to delete can't be written yet";
    m_again.start();
}

bool ProfilesToDelete::write() const
{
    if (!m_names.isEmpty())
    {
        const QByteArray text = m_names.join(u'\n').toLatin1() + '\n';
        QSaveFile file(m_file);
        if (file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit()) { return true; }
    }
    return (QFile::remove(m_file) || !QFile::exists(m_file)) && m_names.isEmpty();
}

} // namespace hub
