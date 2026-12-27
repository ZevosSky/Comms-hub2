/**
 * @file PageFrame.h
 * @brief The part of a window that shows the selected page: find bar, page or placeholder, and the status pill.
 */
#pragma once

#include "ui/Controls.h"
#include "ui/Windows.h"

#include <QBasicTimer>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>

class QLineEdit;

namespace hub
{

/** Find in page. Exists only while it is open. */
class FindBar : public QWidget
{
    Q_OBJECT

public:
    FindBar(HubActions& actions, const QString& serviceName, QWidget* parent);
    void focusInput();
    void setResult(int active, int total);

signals:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void search(bool forward);

    HubActions& m_actions;
    QTimer m_delay { this };          ///< Runs only between a key press and the search it starts.
    QLineEdit* m_input;      // Children, owned by Qt's parent link.
    QLabel* m_count;
    IconButton* m_previous;
    IconButton* m_next;
};

/** A quiet spinner. Its timer runs only while it is on screen. */
class BusyMark : public QWidget
{
    Q_OBJECT

public:
    explicit BusyMark(QWidget* parent);
    QSize sizeHint() const override { return { 28, 28 }; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void timerEvent(QTimerEvent* event) override;

private:
    QBasicTimer m_timer;
    int m_angle = 0;
};

/** Holds the borrowed page, or a placeholder when there is nothing to show. */
class PageArea : public QWidget
{
    Q_OBJECT

public:
    PageArea(HubActions& actions, const QString& emptyTitle, QWidget* parent);
    ~PageArea() override; ///< Gives the page back before Qt deletes this widget's children.

    void showPage(QWidget* page);
    void showPlaceholder(const PagePlaceholder& content);
    void render(const HubSnapshot& snapshot);
    QWidget* page() const { return m_page; }

signals:
    void addRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;

private:
    struct Content
    {
        QString eyebrow;
        QString title;
        QString body;
        QString action;
        bool busy = false;
        bool adds = false;       ///< The button opens the "Add app" dialog instead of reloading.
        bool operator==(const Content&) const = default;
    };

    void releasePage();
    void hidePage();
    void refresh();
    Content content() const;

    HubActions& m_actions;
    QString m_emptyTitle;
    QPointer<QWidget> m_page;    ///< Borrowed. Ours only while its parent is this widget.
    std::optional<PagePlaceholder> m_placeholder;
    QPointer<QWidget> m_card;    ///< The placeholder on screen; a child that exists only while it is shown.
    Content m_shown;
    bool m_hasApps = true;
    bool m_hasHiddenApps = false;
};

/** Short-lived messages. Errors stay longer, win over info and can be dismissed. */
class StatusPill : public QWidget
{
    Q_OBJECT

public:
    explicit StatusPill(QWidget* parent);
    void showMessage(const QString& text, Tone tone, const StatusAction& action = {});
    QString text() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return { 0, 26 }; }

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Message
    {
        QString text;
        Tone tone = Tone::Info;
        StatusAction action;
        qint64 expiresAt = 0;
    };

    void removeAt(qsizetype index);
    qsizetype currentIndex() const;
    void expire();
    void refresh();
    QRect pillRect() const;
    int controlsWidth() const;   ///< Room at the right end for the buttons of the message that is shown.
    void placeControls();

    QList<Message> m_messages;   ///< At most four.
    QTimer m_expiry { this };             ///< Single shot, set to the next expiry. Stopped when there is no message.
    QVariantAnimation m_fade { this };    ///< Runs for a fraction of a second when the last message leaves.
    Message m_drawn;             ///< Kept while it fades out.
    QPushButton* m_action;       // Children.
    IconButton* m_dismiss;
};

/** Find bar and page area stacked; what the main window and the bubble share. */
class PageFrame : public QWidget
{
    Q_OBJECT

public:
    PageFrame(HubActions& actions, const QString& emptyTitle, QWidget* parent);

    PageArea& area() { return *m_area; }
    void render(const HubSnapshot& snapshot);
    void openFind();
    void closeFind();
    bool isFindOpen() const { return !m_find.isNull(); }
    void setFindResult(int active, int total);

signals:
    void findToggled(bool open);

private:
    void removeFind();

    HubActions& m_actions;
    QLabel* m_elsewhere;         // Children.
    PageArea* m_area;
    QPointer<FindBar> m_find;    ///< Child that exists only while open.
    QString m_activeId;
    QString m_activeName;
};

} // namespace hub
