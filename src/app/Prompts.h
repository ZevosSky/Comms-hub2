/**
 * @file Prompts.h
 * @brief Questions to the user that never block: no nested event loop, plain text only, exactly one answer each.
 */
#pragma once

#include "boxes/Box.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <memory>

namespace hub
{

struct Question
{
    bool warning = false;
    QString title;             ///< Of the window. Not every window shows one, so nothing may depend on it.
    QString text;
    QString detail;
    /**
     * Left to right, in the same order everywhere: first the safe answer, last what was asked for. The answer is an index
     * into this list. The first is also the default button and the answer for Esc, closing the box and losing its window.
     */
    QStringList buttons;
    QString checkbox;          ///< Empty: no check box.
    bool checked = false;
    bool byUser = false;       ///< The user has just asked for what it is about. However many a page has open, there is room for it.
    bool fromPage = false;     ///< See Sheet::setAskedByPage().
};

struct Answer
{
    int button = 0;
    bool checked = false;
};

class Prompts : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~Prompts() override;

    /**
     * Shows a question over `parent` (null: a window of its own). `done` runs once, unless this object or `context` goes
     * first. When too many questions are open already, it runs at once with the safe answer.
     * Clicks and keys count only after the box has been in front for half a second without any.
     * Returns the box so that the caller can withdraw the question with close(); that is the safe answer as well.
     */
    QPointer<Box> ask(QWidget* parent, const Question& question, QObject* context, std::function<void(const Answer&)> done);

    int openCount() const;
    void discardAll(); ///< Closes every question without running its answer. For shutdown.

private:
    using Done = std::function<void(const Answer&)>;
    struct Open
    {
        QPointer<Box> box;
        std::shared_ptr<Done> done; ///< Emptied by the first answer, or by discardAll().
    };
    QList<Open> m_open;
};

} // namespace hub
