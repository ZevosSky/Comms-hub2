/**
 * @file PaceKeeper.h
 * @brief Watches the windows and what pages say of themselves, and tells every page how fast it may draw. See core/Pace.h.
 *
 * It alone calls WebView::setPace(). A page it knows nothing of, or that does not answer, runs at full speed.
 */
#pragma once

#include "core/Pace.h"

#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

namespace hub
{

class WebView;

class PaceKeeper : public QObject
{
    Q_OBJECT

public:
    using IsSelected = std::function<bool(const WebView&)>;
    using Clock = std::function<qint64()>;                  ///< Monotonic milliseconds.

    PaceKeeper(IsSelected isSelected, Clock clock, QObject* parent = nullptr);
    ~PaceKeeper() override;

    void add(WebView& view);                                ///< Until it is destroyed. Before it loads anything.
    void setMaySlow(bool may);                              ///< The user's switch.
    void review();                                          ///< Another app was chosen.
    void hasNews(const WebView& view);                      ///< An alert, say. For a moment it is drawn at full speed.

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Page;
    void review(Page& page);
    void reviewSoon();
    void hurry(Page& page);
    void look(Page& page) const;
    void ask(Page& page);
    void answered(const WebView* view, int question, bool busy);
    void arm();

    IsSelected m_isSelected;
    Clock m_clock;
    std::vector<std::unique_ptr<Page>> m_pages;
    QTimer m_next { this };                                 ///< Runs only while time alone can change a pace.
    bool m_maySlow = true;
    bool m_isDue = false;
};

} // namespace hub
