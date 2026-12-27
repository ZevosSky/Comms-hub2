/**
 * @file ScreenPicker.cpp
 * @brief Screen-share picker.
 */
#include "engine/qtwebengine/ScreenPicker.h"

#include <QAbstractItemModel>
#include <QDialogButtonBox>
#include <QItemSelectionModel>
#include <QLabel>
#include <QListView>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace hub
{

ScreenPicker::ScreenPicker(const QWebEngineDesktopMediaRequest& request, const QString& serviceName, const QString& origin, QWidget& parent)
    : QDialog(&parent), m_request(request)
{
    setObjectName(u"screenPicker"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(u"Share your screen"_s);
    setWindowModality(Qt::WindowModal);
    resize(460, 440);

    auto* layout = new QVBoxLayout(this);
    auto* heading = new QLabel(u"%1 wants to share your screen"_s.arg(serviceName), this);
    heading->setTextFormat(Qt::PlainText);
    heading->setWordWrap(true);
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    layout->addWidget(heading);
    auto* detail = new QLabel(u"Requested by the page at %1, or by a page inside it. Choose what it may see."_s.arg(origin), this);
    detail->setTextFormat(Qt::PlainText);
    detail->setWordWrap(true);
    layout->addWidget(detail);

    addList(u"Screens"_s, m_request.screensModel(), u"screens"_s);
    addList(u"Windows"_s, m_request.windowsModel(), u"windows"_s);

    // On Wayland the desktop asks the user itself and lists nothing until that is done.
    m_empty = new QLabel(u"No screen or window is listed yet. Your desktop may be asking you to choose in a window of its own."_s, this);
    m_empty->setWordWrap(true);
    layout->addWidget(m_empty);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_share = buttons->addButton(u"Share"_s, QDialogButtonBox::AcceptRole);
    m_share->setObjectName(u"share"_s);
    // Enter must not share by accident.
    m_share->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &ScreenPicker::share);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    QTimer::singleShot(2min, this, &QDialog::reject);
    updateButtons();
}

ScreenPicker::~ScreenPicker()
{
    if (!m_answered) { m_request.cancel(); }
}

bool ScreenPicker::isOpenIn(const QWidget& window)
{
    const QList<ScreenPicker*> pickers = window.findChildren<ScreenPicker*>();
    return std::ranges::any_of(pickers, [](const ScreenPicker* picker) { return picker->isVisible(); });
}

void ScreenPicker::addList(const QString& title, QAbstractItemModel* model, const QString& name)
{
    auto* label = new QLabel(title, this);
    auto* list = new QListView(this);
    list->setObjectName(name);
    list->setModel(model);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setTextElideMode(Qt::ElideRight);
    list->setAccessibleName(title);
    label->setBuddy(list);
    layout()->addWidget(label);
    layout()->addWidget(list);
    m_lists.append(list);

    connect(list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this, list] { choose(list); });
    // Sources come and go while the dialog is open.
    connect(model, &QAbstractItemModel::rowsInserted, this, &ScreenPicker::updateButtons);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &ScreenPicker::updateButtons);
    connect(model, &QAbstractItemModel::modelReset, this, &ScreenPicker::updateButtons);
}

void ScreenPicker::choose(QListView* list)
{
    // One source at a time over both lists.
    if (list->selectionModel()->hasSelection())
    {
        for (QListView* other : std::as_const(m_lists)) { if (other != list) { other->clearSelection(); } }
    }
    updateButtons();
}

void ScreenPicker::updateButtons()
{
    const auto isEmpty = [](const QListView* list) { return list->model()->rowCount() == 0; };
    const auto isChosen = [](const QListView* list) { return list->selectionModel()->hasSelection(); };
    m_empty->setVisible(std::ranges::all_of(m_lists, isEmpty));
    m_share->setEnabled(std::ranges::any_of(m_lists, isChosen));
}

void ScreenPicker::share()
{
    for (qsizetype i = 0; i < m_lists.size(); ++i)
    {
        const QModelIndexList chosen = m_lists.at(i)->selectionModel()->selectedIndexes();
        if (chosen.isEmpty()) { continue; }
        m_answered = true;
        const QPointer<ScreenPicker> self(this);
        emit handingOver(true);
        if (i == 0) { m_request.selectScreen(chosen.constFirst()); }
        else { m_request.selectWindow(chosen.constFirst()); }
        if (!self) { return; }
        emit handingOver(false);
        accept();
        return;
    }
}

} // namespace hub
