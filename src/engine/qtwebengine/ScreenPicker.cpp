/**
 * @file ScreenPicker.cpp
 * @brief Screen-share picker.
 */
#include "engine/qtwebengine/ScreenPicker.h"

#include <QAbstractItemModel>
#include <QBoxLayout>
#include <QItemSelectionModel>
#include <QListView>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>

#include <algorithm>
#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace hub
{

namespace
{

constexpr int Share = 1;                                    // The second button.
constexpr QLatin1StringView Titles[] { "Screens"_L1, "Windows"_L1 };

/** When the chosen window closes, Qt chooses the one next to it, and others would see what nobody has picked. Here it chooses none. */
class SourceList final : public QListView
{
public:
    using QListView::QListView;

protected:
    void rowsAboutToBeRemoved(const QModelIndex& parent, int first, int last) override
    {
        if (const int row = currentIndex().row(); row >= first && row <= last) { selectionModel()->clear(); }
        QListView::rowsAboutToBeRemoved(parent, first, last);
    }
};

} // namespace

ScreenPicker::ScreenPicker(const QWebEngineDesktopMediaRequest& request, const QString& serviceName, const QString& asker, QWidget& parent)
    : Box(u"Share your screen"_s, u"%1 wants to share your screen"_s.arg(serviceName), asker + u" Choose which screen or window others see."_s,
          { u"Don't share"_s, u"Share"_s }, &parent, 34), m_request(request)
{
    setObjectName(u"screenPicker"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowModality(Qt::WindowModal);
    setAskedByPage();
    // Enter must not share by accident.
    buttons().at(Share)->setObjectName(u"share"_s);
    buttons().at(Share)->setAutoDefault(false);

    m_tabs = new QTabBar(this);
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setAccessibleName(u"What to share"_s);
    m_pages = new QStackedWidget(this);
    m_pages->setFixedHeight(em(15));
    // On Wayland the desktop asks the user itself and lists nothing until that is done.
    m_empty = new PlainText(u"No screen or window is listed yet. Your desktop may be asking you to choose in a window of its own."_s, QPalette::PlaceholderText, this);
    m_empty->setContentsMargins(Reach, 20, Reach, 0);
    body().addSpacing(14);
    body().addWidget(m_tabs, 0, Qt::AlignLeft);
    body().addSpacing(8);
    body().addWidget(m_pages);
    body().addWidget(m_empty);

    addList(u"screens"_s, m_request.screensModel());
    addList(u"windows"_s, m_request.windowsModel());
    connect(m_tabs, &QTabBar::currentChanged, m_pages, &QStackedWidget::setCurrentIndex);
    setTabOrder(m_tabs, m_lists.at(0));
    setTabOrder(m_lists.at(0), m_lists.at(1));
    setTabOrder(m_lists.at(1), buttons().constFirst());

    QTimer::singleShot(2min, this, &QDialog::reject);
    refresh();
}

ScreenPicker::~ScreenPicker()
{
    if (!m_answered) { m_request.cancel(); }
}

bool ScreenPicker::isOpenIn(const QWidget& window)
{
    const QList<ScreenPicker*> pickers = window.findChildren<ScreenPicker*>();
    return std::ranges::any_of(pickers, [](const ScreenPicker* picker) { return picker->isOpen(); });
}

void ScreenPicker::addList(const QString& name, QAbstractItemModel* model)
{
    auto* list = new SourceList(this);
    list->setObjectName(name);
    list->setFrameShape(QFrame::NoFrame);
    list->ensurePolished();                                 // Or rows that are there already get the places of a plainer look, one over the other.
    list->setModel(model);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setTextElideMode(Qt::ElideRight);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setMouseTracking(true);
    list->setAccessibleName(Titles[m_lists.size()]);
    m_tabs->addTab(QString());
    m_pages->addWidget(list);
    m_lists.append(list);

    connect(list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, list] { choose(list); });
    // Sources come and go while the dialog is open.
    connect(model, &QAbstractItemModel::rowsInserted, this, &ScreenPicker::refresh);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &ScreenPicker::refresh);
    connect(model, &QAbstractItemModel::modelReset, this, &ScreenPicker::refresh);
}

void ScreenPicker::choose(QListView* list)
{
    // One source at a time over both lists.
    if (list->selectionModel()->hasSelection())
    {
        for (QListView* other : std::as_const(m_lists)) { if (other != list) { other->clearSelection(); } }
    }
    refresh();
}

void ScreenPicker::refresh()
{
    const auto isChosen = [](const QListView* list) { return list->selectionModel()->hasSelection(); };
    const auto count = [this](int index) { return m_lists.at(index)->model()->rowCount(); };
    for (int index = 0; index < m_lists.size(); ++index)
    {
        m_tabs->setTabText(index, u"%1 %2"_s.arg(Titles[index]).arg(count(index)));
        m_tabs->setTabEnabled(index, count(index) > 0);     // The bar goes to the other one by itself.
    }
    const bool any = count(0) + count(1) > 0;
    m_tabs->setVisible(any);
    m_pages->setVisible(any);
    m_empty->setVisible(!any);
    buttons().at(Share)->setEnabled(std::ranges::any_of(m_lists, isChosen));
}

/** False if this object is gone. */
bool ScreenPicker::share()
{
    const QPointer<ScreenPicker> self(this);
    for (qsizetype i = 0; i < m_lists.size(); ++i)
    {
        const QModelIndexList chosen = m_lists.at(i)->selectionModel()->selectedIndexes();
        if (chosen.isEmpty()) { continue; }
        m_answered = true;
        emit handingOver(true);
        if (i == 0) { m_request.selectScreen(chosen.constFirst()); }
        else { m_request.selectWindow(chosen.constFirst()); }
        if (self) { emit handingOver(false); }
        break;
    }
    return self;
}

void ScreenPicker::done(int answer)
{
    if (answer != Share || share()) { Box::done(answer); }
}

} // namespace hub
