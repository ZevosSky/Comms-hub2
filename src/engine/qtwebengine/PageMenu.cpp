/**
 * @file PageMenu.cpp
 * @brief Right-click menu: spelling, editing, links, pictures, and the plain page.
 */
#include "engine/qtwebengine/PageMenu.h"

#include "engine/qtwebengine/LivePage.h"

#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QWebEngineContextMenuRequest>
#include <QWebEngineHistory>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxSuggestions = 5;

/** The page in front of the app decides what a link may do; the menu only passes it on. */
void addLink(QMenu& menu, LivePage& live, const QString& label, const QUrl& url)
{
    menu.addAction(label, &live, [&live, url]
    {
        const LivePage::Busy busy(live);
        if (live.delegate()) { live.delegate()->externalLink(*live.webView(), url, true); }
    });
}

} // namespace

void showPageMenu(LivePage& live, const QPoint& globalPosition)
{
    using Page = QWebEnginePage;
    using Request = QWebEngineContextMenuRequest;

    const Request* request = live.view().lastContextMenuRequest();
    if (!request) { return; }

    // A busy page answers late, and then to every right click. There is one menu, the last. If it is another one that has
    // been opened since, the user is busy with that.
    for (QMenu* earlier : live.view().findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly)) { earlier->close(); }
    if (QApplication::activePopupWidget()) { return; }

    auto* menu = new QMenu(&live.view());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto add = [&](const QString& label, Page::WebAction action, bool enabled = true)
    {
        menu->addAction(label, &live.page(), [&page = live.page(), action] { page.triggerAction(action); })->setEnabled(enabled);
    };

    const Request::EditFlags can = request->editFlags();
    if (request->isContentEditable())
    {
        if (!request->misspelledWord().isEmpty())
        {
            const QStringList suggestions = request->spellCheckerSuggestions().mid(0, MaxSuggestions);
            for (const QString& word : suggestions)
            {
                menu->addAction(word, &live.page(), [&page = live.page(), word] { page.replaceMisspelledWord(word); });
            }
            if (suggestions.isEmpty()) { menu->addAction(u"No spelling suggestions"_s)->setEnabled(false); }
            menu->addSeparator();
        }
        add(u"Undo"_s, Page::Undo, can.testFlag(Request::CanUndo));
        add(u"Redo"_s, Page::Redo, can.testFlag(Request::CanRedo));
        menu->addSeparator();
        add(u"Cut"_s, Page::Cut, can.testFlag(Request::CanCut));
        add(u"Copy"_s, Page::Copy, can.testFlag(Request::CanCopy));
        add(u"Paste"_s, Page::Paste, can.testFlag(Request::CanPaste));
        add(u"Paste as plain text"_s, Page::PasteAndMatchStyle, can.testFlag(Request::CanPaste));
        add(u"Select all"_s, Page::SelectAll, can.testFlag(Request::CanSelectAll));
        menu->addSeparator();
    }
    else if (!request->selectedText().trimmed().isEmpty())
    {
        add(u"Copy"_s, Page::Copy);
        menu->addSeparator();
    }

    if (const QUrl link = request->linkUrl(); !link.isEmpty())
    {
        addLink(*menu, live, u"Open link in browser"_s, link);
        const bool mail = link.scheme() == "mailto"_L1;
        const QString text = mail ? link.path(QUrl::FullyDecoded) : link.toString(QUrl::FullyEncoded);
        menu->addAction(mail ? u"Copy email address"_s : u"Copy link address"_s, menu, [text] { QGuiApplication::clipboard()->setText(text); });
        menu->addSeparator();
    }

    const Request::MediaType media = request->mediaType();
    if (media == Request::MediaTypeImage && !request->mediaUrl().isEmpty())
    {
        add(u"Copy image"_s, Page::CopyImageToClipboard);
        add(u"Save image"_s, Page::DownloadImageToDisk);
        menu->addSeparator();
    }

    if (menu->isEmpty() && media != Request::MediaTypeVideo && media != Request::MediaTypeAudio)
    {
        const QWebEngineHistory* history = live.page().history();
        add(u"Back"_s, Page::Back, history->canGoBack());
        add(u"Forward"_s, Page::Forward, history->canGoForward());
        if (WebView* const view = live.webView()) { menu->addAction(u"Reload"_s, view, [view] { view->reload(false); }); }
        menu->addSeparator();
        addLink(*menu, live, u"Open page in browser"_s, live.currentUrl());
        menu->addSeparator();
    }
    menu->addAction(u"Inspect"_s, &live, [&live]
    {
        live.openDevTools();
        live.page().triggerAction(Page::InspectElement);
    });
    menu->popup(globalPosition);
}

} // namespace hub
