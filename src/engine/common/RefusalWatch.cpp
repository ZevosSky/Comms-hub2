/**
 * @file RefusalWatch.cpp
 * @brief See RefusalWatch.h.
 */
#include "engine/common/RefusalWatch.h"

#include <QPointer>

#include <utility>

namespace hub
{

using namespace Qt::StringLiterals;

RefusalWatch::RefusalWatch(Ask ask, QObject* parent) : QObject(parent), m_ask(std::move(ask))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &RefusalWatch::look);
}

void RefusalWatch::forget()
{
    setLoading();
    m_isDoubtful = false;
}

void RefusalWatch::setLoading()
{
    ++m_asked;
    m_timer.stop();
}

void RefusalWatch::setLoaded(int status)
{
    if (status != 0) { m_isDoubtful = status == Refused; }
    if (m_isDoubtful) { m_timer.start(waitMs); }
}

void RefusalWatch::look()
{
    // A check can be in a closed part of the page, where no script sees it. It leaves its answer in a hidden field outside. A frame that
    // cannot be seen is none: some sites put one into every page.
    const QString script = u"(() => {"
                            "const use = 'button, select, textarea, iframe, frame, object, embed, canvas, video, [role=button], [role=checkbox], [contenteditable]';"
                            "const isSeen = (one) => one.checkVisibility({ visibilityProperty: true });"
                            "const isCheck = (one) => one.matches('input, form') || one.shadowRoot || one.localName.includes('-');"
                            "return [...document.querySelectorAll('*')].some((one) => isCheck(one) || (one.matches(use) && isSeen(one))) ? 1 : 2; })()"_s;
    m_ask(script, [self = QPointer<RefusalWatch>(this), asked = ++m_asked](int answer)
    {
        constexpr int NothingToUse = 2;                     // 0 is no answer.
        if (!self || self->m_asked != asked || answer != NothingToUse) { return; }
        self->m_isDoubtful = false;
        emit self->refused();
    });
}

} // namespace hub
