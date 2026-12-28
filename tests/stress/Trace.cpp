/**
 * @file Trace.cpp
 * @brief See Trace.h.
 */
#include "Trace.h"

#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QWindow>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

/** Without the last "}", which end() writes. */
QByteArray unfinished(const QJsonObject& json)
{
    QByteArray line = QJsonDocument(json).toJson(QJsonDocument::Compact);
    line.chop(1);
    return line;
}

} // namespace

std::optional<TraceFile> TraceFile::read(const QString& path, QString* problem)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        *problem = u"%1 cannot be read: %2"_s.arg(path, file.errorString());
        return std::nullopt;
    }
    TraceFile trace;
    while (!file.atEnd())
    {
        QByteArray line = file.readLine().trimmed();
        if (line.isEmpty()) { continue; }
        QJsonObject json = QJsonDocument::fromJson(line).object();
        if (json.isEmpty()) { json = QJsonDocument::fromJson(line + '}').object(); }
        if (json.contains("do"_L1))
        {
            Step step = stepFromJson(json.value("do"_L1).toObject());
            step.number = json.value("step"_L1).toInt();
            trace.steps.append(step);
        }
        else if (json.contains("seed"_L1) && trace.head.isEmpty()) { trace.head = json; }
    }
    if (trace.head.isEmpty())
    {
        *problem = u"%1 is not a trace: its first line should have the seed."_s.arg(path);
        return std::nullopt;
    }
    return trace;
}

bool Trace::open(const QString& folder)
{
    m_folder = folder;
    m_file.setFileName(folder + u"/trace.jsonl"_s);
    return QDir().mkpath(folder) && m_file.open(QIODevice::WriteOnly);
}

void Trace::write(const QByteArray& bytes)
{
    m_file.write(bytes);
    m_file.flush();
}

void Trace::head(const QJsonObject& line)
{
    write(QJsonDocument(line).toJson(QJsonDocument::Compact) + '\n');
}

void Trace::begin(const Step& step, qint64 atMs, const QJsonObject& before)
{
    write(unfinished({ { "step"_L1, step.number }, { "at"_L1, atMs }, { "do"_L1, toJson(step) }, { "before"_L1, before } }));
    m_inLine = true;
}

void Trace::end(const QJsonObject& more)
{
    QByteArray rest = QJsonDocument(more).toJson(QJsonDocument::Compact);
    rest.front() = ',';
    write((more.isEmpty() ? QByteArray("}") : rest) + '\n');
    m_inLine = false;
}

void Trace::hang(int milliseconds)
{
    const QByteArray complaint = "\"complaints\":[{\"rule\":\"hang\",\"text\":\"No answer for " + QByteArray::number(milliseconds) + " ms\"}]}\n";
    write((m_inLine ? "," : "{") + complaint);
}

QString Trace::picture(const QString& name, bool small)
{
    QScreen* const screen = QGuiApplication::primaryScreen();
    if (!screen) { return {}; }
    QImage image;
    if (QGuiApplication::platformName() == "offscreen"_L1)
    {
        // Without a desktop there is no picture of all of it, only one of each window.
        image = QImage(screen->size(), QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        QPainter painter(&image);
        QWindowList windows = QGuiApplication::topLevelWindows();
        std::ranges::stable_partition(windows, [](const QWindow* window) { return window != QGuiApplication::modalWindow() && window->type() != Qt::Popup; });
        for (const QWindow* window : std::as_const(windows)) { if (window->isExposed()) { painter.drawPixmap(window->geometry(), screen->grabWindow(window->winId())); } }
    }
    else { image = screen->grabWindow(0).toImage(); }
    if (image.isNull()) { return {}; }
    const QString file = name + (small ? u".jpg"_s : u".png"_s);
    if (small) { image = image.scaled(image.size() / 2, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB888); }
    return image.save(m_folder + u'/' + file, nullptr, small ? 60 : -1) ? file : QString();
}

} // namespace stress
