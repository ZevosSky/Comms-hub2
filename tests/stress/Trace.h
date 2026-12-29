/**
 * @file Trace.h
 * @brief The record of a run: one line of JSON for each step, and pictures beside it.
 *
 * A line is begun before its step and ended after it, and all of it is on the disk at once. When the program dies in
 * between, the last line lacks its end; "}" makes it whole again, and it names the step that did it.
 */
#pragma once

#include "Step.h"

#include <QFile>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>

namespace stress
{

/** Something is wrong. `rule` is one of the names in Checks.cpp or Presses.cpp; the shrinker looks for it. */
struct Complaint
{
    QString rule;
    QString text;
};

struct TraceFile
{
    QJsonObject head;                                       ///< The first line: seed, options, versions.
    QList<Step> steps;
    static std::optional<TraceFile> read(const QString& path, QString* problem);
};

class Trace
{
public:
    /** The folder is made. False: it cannot be written. */
    bool open(const QString& folder);

    void head(const QJsonObject& line);
    void begin(const Step& step, qint64 atMs, const QJsonObject& before);
    void end(const QJsonObject& more);                      ///< Everything that is known after the step.
    /** Of the whole screen, as a user sees it now. Returns the file's name. `small`: half the size and packed closer. */
    QString picture(const QString& name, bool small);
    /** The same, packed so small that the log of a build machine can hold it. See --pictures-in-log of tools/stress.py. */
    QString pictureForLog(const QString& name);
    /** For another thread, in the last moment: the step that runs is the one that hangs. */
    void hang(int milliseconds);

private:
    void write(const QByteArray& bytes);

    QString m_folder;
    QFile m_file;
    bool m_inLine = false;
};

} // namespace stress
