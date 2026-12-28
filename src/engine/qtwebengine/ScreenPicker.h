/**
 * @file ScreenPicker.h
 * @brief Asks whether a page may show the screen to others, and which screen or window, in one box. Port of electron/screenShare.js.
 */
#pragma once

#include "boxes/Box.h"

#include <QWebEngineDesktopMediaRequest>

class QListView;
class QStackedWidget;
class QTabBar;

namespace hub
{

/**
 * Nothing is chosen in advance and only "Share" shares: closing it, the time running out and the page going away all
 * refuse. Deletes itself. The engine gives names only, no pictures of the screens and windows and no choice about sound.
 */
class ScreenPicker final : public Box
{
    Q_OBJECT

public:
    /** `asker`: see WebViewDelegate::screenAsker(). */
    ScreenPicker(const QWebEngineDesktopMediaRequest& request, const QString& serviceName, const QString& asker, QWidget& parent);
    ~ScreenPicker() override;

    /** True when a window already shows one: a second request has to wait for the user's next click in the page. */
    static bool isOpenIn(const QWidget& window);

    void done(int answer) override;

signals:
    /** True just before the choice is handed to the engine, false right after. The engine checks it in between. */
    void handingOver(bool now);

private:
    void addList(const QString& name, QAbstractItemModel* model);
    void choose(QListView* list);
    void refresh();
    bool share();

    QWebEngineDesktopMediaRequest m_request;
    QTabBar* m_tabs;           // Children of this dialog.
    QStackedWidget* m_pages;
    QList<QListView*> m_lists; ///< Screens, then windows.
    PlainText* m_empty;
    bool m_answered = false;
};

} // namespace hub
