/**
 * @file ServiceDialog.cpp
 * @brief See ServiceDialog.h.
 */
#include "ui/dialogs/ServiceDialog.h"

#include "core/Catalog.h"
#include "core/UrlPolicy.h"
#include "ui/Format.h"
#include "ui/Icons.h"
#include "ui/ThemeHost.h"
#include "ui/Words.h"
#include "ui/dialogs/Questions.h"

#include <QApplication>
#include <QBoxLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QHostAddress>
#include <QKeyEvent>
#include <QPointer>
#include <QStandardPaths>
#include <QTimer>

namespace hub
{

namespace
{

constexpr qint64 PictureMaximumBytes = 2 * 1024 * 1024;

/** A one-word host is valid on a local network, but a typo such as "outlook" looks the same. */
bool looksLocal(const QUrl& url)
{
    const QString host = url.host();
    return !host.contains(u'.') && !host.contains(u':') && host != QLatin1String("localhost");
}

/** What goes there never sees a network. */
bool isThisComputer(const QUrl& url)
{
    const QString host = url.host();
    return host == QLatin1String("localhost") || host.endsWith(QLatin1String(".localhost")) || QHostAddress(host).isLoopback();
}

} // namespace

ServiceDialog::ServiceDialog(HubActions& actions, const HubSnapshot& snapshot, const QString& id, int room, QWidget* parent) : Sheet(parent), m_actions(actions)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("serviceDialog"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSizeConstraint(QLayout::SetFixedSize);

    if (const ServiceRow* existing = snapshot.find(id))
    {
        m_original = existing->service;
        m_form.isNew = false;
        m_form.builtIn = m_original.builtIn;
        m_form.address = m_original.url;
        m_form.draft = { .id = m_original.id, .name = m_original.name, .address = m_original.url.toString(), .icon = m_original.icon, .iconFile = {},
                         .enabled = m_original.enabled, .keepAlive = m_original.keepAlive };
        m_form.focus = QStringLiteral("name");
        setWindowTitle(QStringLiteral("Edit ") + format::singleLine(m_original.name, 80));
        validate();
        makeForm();
    }
    else
    {
        m_snapshot = snapshot;
        m_picker.room = room;
        m_picker.content = picker::content(snapshot, {});
        setWindowTitle(QStringLiteral("Add an app"));
        makePicker();
    }
    connect(&ThemeHost::instance(), &ThemeHost::changed, this, [this]
    {
        if (isPicking())
        {
            m_picker = m_pickerView->picker();
            makePicker();
            return;
        }
        m_form = m_view->form();
        makeForm();
    });
}

// ---------------------------------------------------------------------------------------------------------- which app

void ServiceDialog::makePicker()
{
    m_pickerView = theme::current().createAppPicker(this);  // Destroys the old one.
    layout()->addWidget(m_pickerView.get());
    connect(m_pickerView.get(), &AppPickerView::typed, this, &ServiceDialog::look);
    connect(m_pickerView.get(), &AppPickerView::picked, this, &ServiceDialog::pick);
    connect(m_pickerView.get(), &AppPickerView::cancelRequested, this, &QDialog::reject);
    m_pickerView->render(m_picker);
    m_pickerView->show();
}

void ServiceDialog::look()
{
    const QString before = m_picker.content.heard;
    m_picker = m_pickerView->picker();
    m_picker.content = picker::content(m_snapshot, m_picker.typed);
    m_pickerView->render(m_picker);
    if (m_picker.content.heard != before) { theme::announce(m_pickerView.get(), m_picker.content.heard, false); }
}

void ServiceDialog::pick(int index)
{
    m_picker = m_pickerView->picker();
    const QVector<const picker::Row*> rows = m_picker.content.rows();
    if (index < 0 || index >= rows.size())
    {
        theme::announce(m_pickerView.get(), m_picker.content.answer, true);
        return;
    }
    const picker::Row row = *rows.at(index);
    if (row.kind == picker::Row::Kind::Hidden)
    {
        // Closed first, because what follows gives the keyboard to the page. It may also destroy this.
        HubActions& actions = m_actions;
        accept();
        actions.setServiceEnabled(row.app, true);
        actions.selectService(row.app);
        return;
    }
    if (row.kind == picker::Row::Kind::Program)
    {
        HubActions& actions = m_actions;                    // The same here, for the other program's window.
        accept();
        actions.addProgram(row.app);
        return;
    }
    // Of a name nobody knows, the address is what is missing.
    const QString focus = row.kind == picker::Row::Kind::Named ? QStringLiteral("address") : QStringLiteral("name");
    if (m_begun == row)
    {
        m_form.focus = focus;
        m_form.cursor = -1;
    }
    else
    {
        picker::Start start = picker::start(row, m_snapshot);
        m_form = { .canGoBack = true, .draft = std::move(start.draft), .nameHint = std::move(start.nameHint), .focus = focus };
        m_nameTouched = false;
        m_addressTouched = false;
        m_begun = row;
    }
    validate();
    change(true);
    theme::announce(m_view.get(), QStringLiteral("Add ") + m_form.draft.name, false);
}

void ServiceDialog::change(bool toForm)
{
    // It was asked for by a click in the old view, which is not over yet.
    const auto putAway = [this](auto& view)
    {
        view->disconnect(this);
        view->hide();
        layout()->removeWidget(view.get());
        view.release()->deleteLater();
    };
    if (toForm)
    {
        putAway(m_pickerView);
        makeForm();
    }
    else
    {
        putAway(m_view);
        makePicker();
    }
    layout()->activate();                                   // At once, or the new view is seen in the old size.
    m_settling.setRemainingTime(QApplication::doubleClickInterval());
    QWidget* view = toForm ? static_cast<QWidget*>(m_view.get()) : m_pickerView.get();
    view->setAttribute(Qt::WA_TransparentForMouseEvents);
    QTimer::singleShot(QApplication::doubleClickInterval(), view, [view] { view->setAttribute(Qt::WA_TransparentForMouseEvents, false); });
    if (QWidget* keyboard = focusWidget()) { keyboard->installEventFilter(this); }
}

/** The Space that picked a row, pressed twice, is no letter of the name. */
bool ServiceDialog::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::KeyPress) { return Sheet::eventFilter(watched, event); }
    if (static_cast<const QKeyEvent*>(event)->key() == Qt::Key_Space && !m_settling.hasExpired()) { return true; }
    watched->removeEventFilter(this);                       // Whoever types is there.
    return false;
}

void ServiceDialog::mousePressEvent(QMouseEvent* event)
{
    if (m_settling.hasExpired()) { Sheet::mousePressEvent(event); }
}

void ServiceDialog::keyPressEvent(QKeyEvent* event)
{
    // The Enter that picked an app, still held, does not also add it.
    const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    if (!enter || !event->isAutoRepeat()) { Sheet::keyPressEvent(event); }
}

// ----------------------------------------------------------------------------------------------------------- the form

void ServiceDialog::makeForm()
{
    m_view = theme::current().createAppForm(this);          // Destroys the old one.
    layout()->addWidget(m_view.get());
    connect(m_view.get(), &AppFormView::edited, this, &ServiceDialog::takeOver);
    connect(m_view.get(), &AppFormView::pictureRequested, this, &ServiceDialog::pickPicture);
    connect(m_view.get(), &AppFormView::saveRequested, this, &ServiceDialog::submit);
    connect(m_view.get(), &AppFormView::backRequested, this, [this]
    {
        m_form = m_view->form();
        change(false);
    });
    connect(m_view.get(), &AppFormView::cancelRequested, this, &QDialog::reject);
    connect(m_view.get(), &AppFormView::removeRequested, this, [this] { askToRemove(this, m_actions, m_original); });
    m_view->render(m_form);
    m_view->show();
}

void ServiceDialog::takeOver()
{
    const QString before = m_form.focus;
    m_form = m_view->form();
    // A message appears once the field was left, not while the first letters are typed.
    if (before == QLatin1String("name") && m_form.focus != before && m_form.draft.name != m_original.name) { m_nameTouched = true; }
    if (before == QLatin1String("address") && m_form.focus != before && m_form.draft.address != m_original.url.toString()) { m_addressTouched = true; }
    validate();
    m_view->render(m_form);
}

void ServiceDialog::validate()
{
    const bool named = !m_form.draft.name.trimmed().isEmpty();
    const url::NormalizedAddress address = url::normalizeServiceAddress(m_form.draft.address);
    m_form.canSave = named && address.error.isEmpty();
    m_form.nameProblem = m_nameTouched && !named ? QStringLiteral("Give the app a name.") : QString();
    m_form.addressProblem = m_addressTouched ? address.error : QString();
    m_form.addressHint.clear();
    if (!address.error.isEmpty()) { return; }
    m_form.address = address.url;
    const catalog::App* app = m_form.builtIn ? nullptr : catalog::forAddress(address.url);
    m_form.pictureName = app && !catalog::isChoice(*app) ? app->name : QString();
    QStringList hints { words::advice(address.url) };
    hints.removeAll(QString());
    if (looksLocal(address.url)) { hints.append(QStringLiteral("This looks like a local network name. Make sure the address is right.")); }
    if (address.insecure && !isThisComputer(address.url))
    {
        hints.append(QStringLiteral("This address isn't encrypted (http://). Anyone on the network could show another site in its place. "
                                    "Use https:// if the app supports it."));
    }
    m_form.addressHint = hints.join(u' ');
}

void ServiceDialog::pickPicture()
{
    auto* picker = new QFileDialog(this, QStringLiteral("Choose a picture"), QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                                   QStringLiteral("Images (*.png *.jpg *.jpeg *.gif *.webp *.ico *.svg)"));
    picker->setAttribute(Qt::WA_DeleteOnClose);
    picker->setFileMode(QFileDialog::ExistingFile);
    connect(picker, &QFileDialog::fileSelected, this, &ServiceDialog::usePicture);
    picker->open();
}

void ServiceDialog::usePicture(const QString& path)
{
    static const QStringList known { QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("gif"),
                                     QStringLiteral("webp"), QStringLiteral("ico"), QStringLiteral("svg") };
    const QFileInfo info(path);
    QString problem;
    if (!known.contains(info.suffix().toLower())) { problem = QStringLiteral("Choose a PNG, JPEG, GIF, WebP, ICO or SVG image."); }
    else if (!info.isFile()) { problem = QStringLiteral("Choose an image file."); }
    else if (info.size() <= 0) { problem = QStringLiteral("That image file is empty."); }
    else if (info.size() > PictureMaximumBytes) { problem = QStringLiteral("Choose an image smaller than 2 MB."); }
    else if (loadPicture(path, 32).isNull()) { problem = QStringLiteral("Comms Hub can't read that image. Try another file."); }

    m_form = m_view->form();
    m_form.pictureProblem = problem;
    if (problem.isEmpty())
    {
        m_form.draft.icon.clear();
        m_form.draft.iconFile = path;
    }
    m_view->render(m_form);
    if (!problem.isEmpty()) { theme::announce(m_view.get(), problem, true); }
}

void ServiceDialog::submit()
{
    m_form = m_view->form();
    m_nameTouched = true;
    m_addressTouched = true;
    validate();
    m_form.problem.clear();
    m_view->render(m_form);
    if (!m_form.canSave) { return; }
    ServiceDraft draft = m_form.draft;
    draft.name = draft.name.trimmed();
    draft.address = draft.address.trimmed();
    draft.keepAlive = m_original.keepAlive && draft.enabled; // A hidden app is not kept awake.

    // Saving draws a new snapshot, which may already have closed this dialog.
    const QPointer<ServiceDialog> self(this);
    const QString error = m_actions.saveService(draft);
    if (!self) { return; }
    if (error.isEmpty())
    {
        accept();
        return;
    }
    m_form.problem = error;
    m_view->render(m_form);
    theme::announce(m_view.get(), error, true);
}

void ServiceDialog::render(const HubSnapshot& snapshot)
{
    if (m_original.id.isEmpty())
    {
        m_snapshot = snapshot;
        if (!isPicking()) { return; }
        m_picker = m_pickerView->picker();
        m_picker.content = picker::content(snapshot, m_picker.typed);
        m_pickerView->render(m_picker);
        return;
    }
    const ServiceRow* row = snapshot.find(m_original.id);
    if (!row)
    {
        reject();
        return;
    }
    // Something else changed the app while the dialog was open, for example "Stay awake" in another window.
    m_original.keepAlive = row->service.keepAlive;
}

} // namespace hub
