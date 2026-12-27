/**
 * @file ScreenPicker.h
 * @brief Lets the user choose the screen or window a page may show to others. Port of electron/screenShare.js.
 */
#pragma once

#include <QDialog>
#include <QWebEngineDesktopMediaRequest>

class QLabel;
class QListView;
class QPushButton;

namespace hub
{

/**
 * Nothing is chosen in advance and only "Share" shares: closing it, the time running out and the page going away all
 * refuse. Deletes itself.
 */
class ScreenPicker final : public QDialog
{
    Q_OBJECT

public:
    ScreenPicker(const QWebEngineDesktopMediaRequest& request, const QString& serviceName, const QString& origin, QWidget& parent);
    ~ScreenPicker() override;

    /** True when a window already shows one: a second request has to wait for the user's next click in the page. */
    static bool isOpenIn(const QWidget& window);

signals:
    /** True just before the choice is handed to the engine, false right after. The engine checks it in between. */
    void handingOver(bool now);

private:
    void addList(const QString& title, QAbstractItemModel* model, const QString& name);
    void choose(QListView* list);
    void updateButtons();
    void share();

    QWebEngineDesktopMediaRequest m_request;
    QList<QListView*> m_lists; ///< Screens, then windows. Children of this dialog.
    QLabel* m_empty;
    QPushButton* m_share;
    bool m_answered = false;
};

} // namespace hub
