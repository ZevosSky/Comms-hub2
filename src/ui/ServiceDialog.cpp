/**
 * @file ServiceDialog.cpp
 * @brief The add/edit dialog, with inline messages and an icon library.
 */
#include "ui/ServiceDialog.h"

#include "core/ConfigStore.h"
#include "core/UrlPolicy.h"
#include "ui/Controls.h"
#include "ui/Format.h"
#include "ui/ServiceList.h"

#include <QBoxLayout>
#include <QButtonGroup>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QRadioButton>
#include <QStandardPaths>

#include <algorithm>

namespace hub
{

namespace
{

constexpr int NameMaximum = 80;
constexpr qint64 IconMaximumBytes = 2 * 1024 * 1024;
constexpr int IconColumns = 4;
constexpr int PictureSide = 44;

/** One picture in the icon grid. A radio button underneath, so the arrow keys and screen readers work. */
class IconOption : public QRadioButton
{
public:
    IconOption(const QPixmap& picture, const QString& label, QWidget* parent) : QRadioButton(parent), m_picture(picture), m_label(label)
    {
        setAccessibleName(label);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAttribute(Qt::WA_Hover);
        setFont(theme::font(0.88));
    }

    QSize sizeHint() const override { return { 118, 94 }; }
    QSize minimumSizeHint() const override { return { 96, 94 }; }

protected:
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }

    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const QColor outline = isChecked() ? theme::withAlpha(theme::Accent, 170) : theme::withAlpha(theme::Line, underMouse() ? 92 : 44);
        theme::paintPanel(painter, QRectF(rect()), 14.0, isChecked() ? QColor(0x0d, 0x2a, 0x40) : theme::Raised, outline);
        painter.drawPixmap(QPointF((width() - PictureSide) / 2.0, 12.0), m_picture);
        painter.setPen(isChecked() ? theme::Bright : theme::TextSoft);
        const QRect textRect(6, 60, width() - 12, 26);
        painter.drawText(textRect, Qt::AlignCenter | Qt::TextSingleLine, fontMetrics().elidedText(m_label, Qt::ElideRight, textRect.width()));
        if (hasFocus()) { theme::paintFocusRing(painter, QRectF(rect()), 14.0); }
    }

private:
    QPixmap m_picture;
    QString m_label;
};

QString nameProblem(const QString& name)
{
    return name.trimmed().isEmpty() ? QStringLiteral("Give the app a name.") : QString();
}

/** A one-word host is valid on a local network, but a typo such as "outlook" looks the same. */
bool looksLocal(const QUrl& url)
{
    const QString host = url.host();
    return !host.contains(u'.') && !host.contains(u':') && host != QLatin1String("localhost");
}

} // namespace

ServiceDialog::ServiceDialog(HubActions& actions, const ServiceRow* existing, QWidget* parent)
    : QDialog(parent), m_actions(actions)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("serviceDialog"));
    if (existing) { m_original = existing->service; }
    else { m_original.icon = QStringLiteral("builtin:globe"); }
    m_icon = m_original.icon;
    const bool editing = !m_original.id.isEmpty();
    const QString name = format::singleLine(m_original.name, NameMaximum);
    const QString heading = editing ? QStringLiteral("Edit ") + name : QStringLiteral("Add app");
    setWindowTitle(editing ? QStringLiteral("App settings") : QStringLiteral("Add app"));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(24, 22, 24, 22);
    outer->setSpacing(0);
    outer->addWidget(makeEyebrow(editing ? QStringLiteral("App settings") : QStringLiteral("New app"), theme::Accent, this));
    outer->addSpacing(4);
    auto* title = new ElidedLabel(1.6, theme::Text, this, QFont::DemiBold);
    title->setText(heading);
    outer->addWidget(title);
    outer->addSpacing(16);

    buildFields(this);
    buildIcons(this);

    m_error = makeLabel(QString(), 0.9, theme::Error, this);
    m_error->setWordWrap(true);
    m_error->hide();
    outer->addWidget(m_error);
    outer->addSpacing(20);

    auto* footer = new QHBoxLayout;
    footer->setSpacing(10);
    if (editing && !m_original.builtIn)
    {
        QPushButton* remove = makeButton(QStringLiteral("Remove app"), "danger", this);
        connect(remove, &QPushButton::clicked, this, [this] { askToRemove(this, m_actions, m_original); });
        footer->addWidget(remove);
    }
    else if (m_original.builtIn)
    {
        QLabel* hint = makeLabel(QStringLiteral("Built-in apps can be hidden and restored later."), 0.88, theme::TextMuted, this);
        hint->setWordWrap(true);
        footer->addWidget(hint, 1);
    }
    footer->addStretch(1);
    QPushButton* cancel = makeButton(QStringLiteral("Cancel"), "ghost", this);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    m_save = makeButton(editing ? QStringLiteral("Save app") : QStringLiteral("Add app"), "primary", this);
    m_save->setDefault(true);
    connect(m_save, &QPushButton::clicked, this, &ServiceDialog::submit);
    footer->addWidget(cancel);
    footer->addWidget(m_save);
    outer->addLayout(footer);

    setFixedWidth(560);
    validate();
    m_name->setFocus(Qt::OtherFocusReason);
}

void ServiceDialog::buildFields(QWidget* parent)
{
    auto* outer = static_cast<QVBoxLayout*>(layout());
    const auto addField = [&](const QString& label, const QString& placeholder, int limit)
    {
        QLabel* caption = makeLabel(label, 0.95, theme::TextSoft, parent, QFont::DemiBold);
        auto* input = new QLineEdit(parent);
        input->setPlaceholderText(placeholder);
        input->setMaxLength(limit);
        input->setAccessibleName(label);
        outer->addWidget(caption);
        outer->addSpacing(6);
        outer->addWidget(input);
        outer->addSpacing(5);
        return input;
    };
    const auto addMessage = [&]
    {
        QLabel* message = makeLabel(QString(), 0.88, theme::TextFaint, parent);
        message->setWordWrap(true);
        outer->addWidget(message);
        outer->addSpacing(13);
        return message;
    };

    m_name = addField(QStringLiteral("Name"), QStringLiteral("Slack, Outlook, Telegram..."), NameMaximum);
    m_name->setText(m_original.name);
    m_nameMessage = addMessage();
    m_address = addField(QStringLiteral("Web address"), QStringLiteral("https://app.example.com"), 2048);
    m_address->setText(m_original.url.toString());
    m_address->setCursorPosition(0);
    m_addressMessage = addMessage();

    m_enabled = new CheckBox(QStringLiteral("Show this app on this device"), parent);
    m_enabled->setChecked(m_original.enabled);
    outer->addWidget(m_enabled);
    outer->addSpacing(18);

    connect(m_name, &QLineEdit::textChanged, this, &ServiceDialog::validate);
    connect(m_address, &QLineEdit::textChanged, this, &ServiceDialog::validate);
    // A message appears once the field was left, not while the first letters are typed.
    connect(m_name, &QLineEdit::editingFinished, this, [this]
    {
        if (!m_name->isModified()) { return; }
        m_nameTouched = true;
        validate();
    });
    connect(m_address, &QLineEdit::editingFinished, this, [this]
    {
        if (!m_address->isModified()) { return; }
        m_addressTouched = true;
        validate();
    });
    const auto explain = [this]
    {
        m_nameTouched = true;
        m_addressTouched = true;
        validate();
    };
    connect(m_name, &QLineEdit::returnPressed, this, explain);
    connect(m_address, &QLineEdit::returnPressed, this, explain);
}

void ServiceDialog::buildIcons(QWidget* parent)
{
    auto* outer = static_cast<QVBoxLayout*>(layout());
    outer->addWidget(makeLabel(QStringLiteral("Icon"), 0.95, theme::TextSoft, parent, QFont::DemiBold));
    outer->addSpacing(8);
    m_icons = new QButtonGroup(this);
    m_iconGrid = new QGridLayout;
    m_iconGrid->setSpacing(10);
    for (int column = 0; column < IconColumns; ++column) { m_iconGrid->setColumnStretch(column, 1); }
    outer->addLayout(m_iconGrid);
    const QString prefix = QStringLiteral("builtin:");
    bool known = false;
    for (const IconChoice& choice : iconLibrary())
    {
        addIconChoice(prefix + choice.key, choice.label, QString());
        known = known || m_original.icon == prefix + choice.key;
    }
    if (!known && !m_original.icon.isEmpty()) { addIconChoice(m_original.icon, QStringLiteral("Custom"), QString()); }
    outer->addSpacing(10);

    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    QPushButton* upload = makeButton(QStringLiteral("Upload custom icon"), "secondary", parent);
    connect(upload, &QPushButton::clicked, this, &ServiceDialog::pickIconFile);
    m_iconMessage = makeLabel(QStringLiteral("PNG, JPEG, GIF, WebP, ICO or SVG, up to 2 MB."), 0.88, theme::TextFaint, parent);
    m_iconMessage->setWordWrap(true);
    row->addWidget(upload);
    row->addWidget(m_iconMessage, 1);
    outer->addLayout(row);
    outer->addSpacing(8);
}

void ServiceDialog::addIconChoice(const QString& icon, const QString& label, const QString& file)
{
    QPixmap picture;
    if (file.isEmpty())
    {
        Service preview = m_original;
        preview.icon = icon;
        picture = servicePixmap(preview, iconsFolder(), PictureSide, devicePixelRatioF(), false);
    }
    else
    {
        picture = QPixmap::fromImage(loadPicture(file, qRound(PictureSide * devicePixelRatioF())));
        picture.setDevicePixelRatio(devicePixelRatioF());
    }
    const int index = static_cast<int>(m_icons->buttons().size());
    auto* option = new IconOption(picture, label, this);
    m_icons->addButton(option);
    m_iconGrid->addWidget(option, index / IconColumns, index % IconColumns);
    option->setChecked(!file.isEmpty() || icon == m_icon);
    connect(option, &QRadioButton::toggled, this, [this, icon, file](bool checked)
    {
        if (!checked) { return; }
        m_icon = icon;
        m_iconFile = file;
    });
}

void ServiceDialog::pickIconFile()
{
    auto* picker = new QFileDialog(this, QStringLiteral("Choose an icon"),
                                   QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                                   QStringLiteral("Images (*.png *.jpg *.jpeg *.gif *.webp *.ico *.svg)"));
    picker->setAttribute(Qt::WA_DeleteOnClose);
    picker->setFileMode(QFileDialog::ExistingFile);
    connect(picker, &QFileDialog::fileSelected, this, &ServiceDialog::useIconFile);
    picker->open();
}

void ServiceDialog::useIconFile(const QString& path)
{
    static const QStringList known { QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("gif"),
                                     QStringLiteral("webp"), QStringLiteral("ico"), QStringLiteral("svg") };
    const QFileInfo info(path);
    QString problem;
    if (!known.contains(info.suffix().toLower())) { problem = QStringLiteral("Choose a PNG, JPEG, GIF, WebP, ICO or SVG image."); }
    else if (!info.isFile()) { problem = QStringLiteral("Choose an image file."); }
    else if (info.size() <= 0) { problem = QStringLiteral("That image file is empty."); }
    else if (info.size() > IconMaximumBytes) { problem = QStringLiteral("Choose an image smaller than 2 MB."); }
    else if (loadPicture(path, PictureSide).isNull()) { problem = QStringLiteral("Comms Hub can't read that image. Try another file."); }

    m_iconMessage->setText(problem.isEmpty() ? QStringLiteral("PNG, JPEG, GIF, WebP, ICO or SVG, up to 2 MB.") : problem);
    setColor(m_iconMessage, problem.isEmpty() ? theme::TextFaint : theme::Error);
    if (!problem.isEmpty())
    {
        theme::announce(m_iconMessage, problem, true);
        return;
    }
    // One "Custom" place in the grid: a second upload replaces the first.
    const QList<QAbstractButton*> options = m_icons->buttons();
    if (options.size() > iconLibrary().size())
    {
        QAbstractButton* previous = options.last();
        m_icons->removeButton(previous);
        m_iconGrid->removeWidget(previous);
        previous->hide();
        previous->deleteLater();
    }
    m_icon.clear();
    m_iconFile = path;
    addIconChoice(QString(), QStringLiteral("Custom"), path);
}

bool ServiceDialog::isValid() const
{
    return nameProblem(m_name->text()).isEmpty() && url::normalizeServiceAddress(m_address->text()).error.isEmpty();
}

void ServiceDialog::validate()
{
    const QString nameError = m_nameTouched ? nameProblem(m_name->text()) : QString();
    m_nameMessage->setText(nameError);
    m_nameMessage->setVisible(!nameError.isEmpty());
    setColor(m_nameMessage, theme::Error);
    setStyleProperty(m_name, "problem", nameError.isEmpty() ? QString() : QStringLiteral("error"));

    const url::NormalizedAddress address = url::normalizeServiceAddress(m_address->text());
    QString message = QStringLiteral("Addresses without http:// or https:// use https://.");
    QString problem;
    if (!address.error.isEmpty())
    {
        if (m_addressTouched)
        {
            message = address.error;
            problem = QStringLiteral("error");
        }
    }
    else
    {
        QStringList warnings;
        if (looksLocal(address.url))
        {
            warnings.append(QStringLiteral("This looks like a local network name. Make sure the address is right."));
        }
        if (address.insecure)
        {
            warnings.append(QStringLiteral("This address isn't encrypted (http://). Use https:// if the app supports it."));
        }
        if (!warnings.isEmpty())
        {
            message = warnings.join(u' ');
            problem = QStringLiteral("warning");
        }
    }
    m_addressMessage->setText(message);
    setColor(m_addressMessage, problem == QLatin1String("error")     ? theme::Error
                               : problem == QLatin1String("warning") ? theme::Warn
                                                                     : theme::TextFaint);
    setStyleProperty(m_address, "problem", problem);
    m_name->setAccessibleDescription(nameError);
    m_address->setAccessibleDescription(message);
    m_save->setEnabled(isValid());
}

void ServiceDialog::submit()
{
    m_nameTouched = true;
    m_addressTouched = true;
    validate();
    if (!isValid()) { return; }
    ServiceDraft draft;
    draft.id = m_original.id;
    draft.name = m_name->text().trimmed();
    draft.address = m_address->text().trimmed();
    draft.icon = m_icon;
    draft.iconFile = m_iconFile;
    draft.enabled = m_enabled->isChecked();
    draft.keepAlive = m_original.keepAlive && draft.enabled; // A hidden app is not kept alive.

    // Saving draws a new snapshot, which may already have closed this dialog.
    const QPointer<ServiceDialog> self(this);
    const QString error = m_actions.saveService(draft);
    if (!self) { return; }
    if (error.isEmpty())
    {
        accept();
        return;
    }
    m_error->setText(error);
    m_error->show();
    theme::announce(m_error, m_error->text(), true);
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
    // Something else changed the app while the dialog was open (for example "Keep alive" from another window).
    m_original.keepAlive = row->service.keepAlive;
}

void ServiceDialog::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    QLinearGradient background(0, 0, 0, height());
    background.setColorAt(0.0, theme::Raised);
    background.setColorAt(1.0, QColor(0x11, 0x18, 0x27));
    painter.fillRect(rect(), background);
}

} // namespace hub
