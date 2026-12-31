/**
 * @file ProfilesToDelete.h
 * @brief The profiles that the user wants gone, until the browser says that they are. In a file too, for when the program ends before.
 *
 * The next start deletes what is in that file. A name that stays there by mistake costs somebody the sign-in he has made since. So the file is
 * written again until that has worked, and a wrong one is deleted: then nobody deletes the others, and what is left of them only takes space.
 */
#pragma once

#include <QString>
#include <QStringList>
#include <QTimer>

namespace hub
{

class ProfilesToDelete
{
public:
    explicit ProfilesToDelete(const QString& file);
    /** Tries it once more, if it has to. */
    ~ProfilesToDelete();
    ProfilesToDelete(const ProfilesToDelete&) = delete;
    ProfilesToDelete& operator=(const ProfilesToDelete&) = delete;

    const QStringList& names() const { return m_names; }
    void add(const QString& name);
    void remove(const QString& name);

private:
    void save();
    bool write() const;

    const QString m_file;
    QStringList m_names;
    QTimer m_again; ///< Runs while the file is not as it should be.
};

} // namespace hub
