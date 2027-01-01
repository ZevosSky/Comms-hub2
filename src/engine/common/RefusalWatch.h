/**
 * @file RefusalWatch.h
 * @brief Whether a site has refused the browser: it answers a page with 403, and what it shows with that neither goes on nor can be used.
 *
 * Many sites answer so while they check who is there. Most of these checks end by themselves in the real page, the others want a click. So
 * this waits, and it says nothing of a page on which there is anything to click or to fill in, but for links.
 */
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

namespace hub
{

class RefusalWatch : public QObject
{
    Q_OBJECT

public:
    /** Runs a script that ends with a number. The answer may come late or never, but not once this object is gone. */
    using Ask = std::function<void(const QString& script, std::function<void(int)> answer)>;
    RefusalWatch(Ask ask, QObject* parent);

    static constexpr int Refused = 403;
    static inline int waitMs = 5000;                        ///< Shorter in tests.

    void forget();                                          ///< Another document is there, or none, or what there is to say has been said.
    void setLoading();                                      ///< The next page is on its way.
    /** All is there that will come. `status`: the server's number, or 0 when the old page stays. */
    void setLoaded(int status);

signals:
    void refused();                                         ///< Once for a document.

private:
    void look();

    const Ask m_ask;
    QTimer m_timer { this };
    int m_asked = 0;                                        ///< To recognise an answer that comes too late.
    bool m_isDoubtful = false;                              ///< This document came with that number, and nothing has been said yet.
};

} // namespace hub
