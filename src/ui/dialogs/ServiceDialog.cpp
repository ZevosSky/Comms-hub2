/**
 * @file ServiceDialog.cpp
 * @brief See ServiceDialog.h.
 */
#include "ui/dialogs/ServiceDialog.h"

#include "core/UrlPolicy.h"
#include "ui/Format.h"
#include "ui/Icons.h"
#include "ui/ThemeHost.h"
#include "ui/dialogs/Questions.h"

#include <QBoxLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>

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

} // namespace

ServiceDialog::ServiceDialog(HubActions& actions, const ServiceRow* existing, QWidget* parent) : Sheet(parent), m_actions(actions)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("serviceDialog"));
    if (existing) { m_original = existing->service; }
    else { m_original.icon = QStringLiteral("builtin:globe"); }
    m_form.isNew = m_original.id.isEmpty();
    m_form.builtIn = m_original.builtIn;
    m_form.draft = { .id = m_original.id, .name = m_original.name, .address = m_original.url.toString(), .icon = m_original.icon, .iconFile = {},
                     .enabled = m_original.enabled, .keepAlive = m_original.keepAlive };
    m_form.focus = QStringLiteral("name");
    setWindowTitle(m_form.isNew ? QStringLiteral("Add an app") : QStringLiteral("Edit ") + format::singleLine(m_original.name, 80));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    validate();
    makeView();
    connect(&ThemeHost::instance(), &ThemeHost::changed, this, [this]
    {
        m_form = m_view->form();
        makeView();
    });
}

void ServiceDialog::makeView()
{
    m_view = theme::current().createAppForm(this);          // Destroys the old one.
    layout()->addWidget(m_view.get());
    connect(m_view.get(), &AppFormView::edited, this, &ServiceDialog::takeOver);
    connect(m_view.get(), &AppFormView::pictureRequested, this, &ServiceDialog::pickPicture);
    connect(m_view.get(), &AppFormView::saveRequested, this, &ServiceDialog::submit);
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
    QStringList hints;
    if (looksLocal(address.url)) { hints.append(QStringLiteral("This looks like a local network name. Make sure the address is right.")); }
    if (address.insecure) { hints.append(QStringLiteral("This address isn't encrypted (http://). Use https:// if the app supports it.")); }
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
    if (m_original.id.isEmpty()) { return; }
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
