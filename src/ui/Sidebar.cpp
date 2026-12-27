/**
 * @file Sidebar.cpp
 * @brief The settings panel. Built once when it opens; render() then only touches what differs.
 */
#include "ui/Sidebar.h"

#include "core/Badges.h"
#include "ui/Format.h"
#include "ui/ServiceList.h"

#include <QBoxLayout>
#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QValidator>
#include <QWheelEvent>

#include <algorithm>
#include <utility>

namespace hub
{

namespace
{

const QColor SectionFill(0x0b, 0x13, 0x22);
const QColor AddressColor(0x8d, 0xa3, 0xbf);
constexpr int WidthMaximum = 440;
constexpr int SleepChoices[] = { 5, 10, 15, 30, 60 };

QColor toneColor(format::ChipTone tone)
{
    switch (tone)
    {
    case format::ChipTone::Ok: return theme::Ok;
    case format::ChipTone::Warn: return theme::Warn;
    case format::ChipTone::Error: return theme::Error;
    case format::ChipTone::Muted: break;
    }
    return theme::TextMuted;
}

/** A row of the apps list: icon, name, state, memory and badge, painted in one go. */
class AppButton : public QPushButton
{
public:
    explicit AppButton(QWidget* parent) : QPushButton(parent)
    {
        setFocusPolicy(Qt::TabFocus);
        setAutoDefault(true);
        setAttribute(Qt::WA_Hover);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void render(const ServiceRow& row, const QString& state, bool active)
    {
        const QString memory = !row.service.enabled ? QString() : format::memory(row.memoryBytes);
        const bool dimmed = format::condition(row) == format::Condition::Asleep || !row.service.enabled;
        const QColor stateColor = toneColor(format::tone(format::condition(row)));
        if (m_row.service.name == row.service.name && m_row.service.icon == row.service.icon && m_row.badge == row.badge
            && m_row.badgeIsAlerts == row.badgeIsAlerts && m_state == state && m_memory == memory && m_active == active
            && m_dimmed == dimmed && m_stateColor == stateColor)
        {
            return;
        }
        m_row = row;
        m_state = state;
        m_memory = memory;
        m_active = active;
        m_dimmed = dimmed;
        m_stateColor = stateColor;
        QStringList parts { format::singleLine(row.service.name), state };
        if (row.memoryBytes >= 0) { parts.append(memory + QStringLiteral(" of memory")); }
        if (row.badge > 0) { parts.append(format::describeBadge(row)); }
        setAccessibleName(parts.join(QStringLiteral(", ")));
        setCursor(row.service.enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }

    QSize sizeHint() const override { return { 180, 50 }; }
    QSize minimumSizeHint() const override { return { 80, 50 }; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const bool hovered = underMouse() && m_row.service.enabled;
        const QRectF area(rect());
        theme::paintPanel(painter, area, 13.0, m_active ? QColor(0x12, 0x2c, 0x45) : hovered ? theme::RaisedHover : QColor(0x10, 0x1a, 0x2e),
                          m_active ? theme::withAlpha(theme::Accent, 105) : hovered ? theme::withAlpha(theme::Line, 62) : QColor());
        painter.drawPixmap(QPointF(10.0, (height() - 28) / 2.0),
                           servicePixmap(m_row.service, iconsFolder(), 28, devicePixelRatioF(), m_dimmed));
        int right = width() - 10;
        if (m_row.badge > 0)
        {
            const QString text = badges::format(m_row.badge);
            const QSizeF size = badgeSize(text);
            paintBadge(painter, QRectF(QPointF(right - size.width(), (height() - size.height()) / 2.0), size), text,
                       m_row.badgeIsAlerts, QColor());
            right -= qRound(size.width()) + 8;
        }
        if (!m_memory.isEmpty())
        {
            painter.setFont(theme::font(0.85));
            painter.setPen(QColor(0xcb, 0xd5, 0xe1));
            const int memoryWidth = painter.fontMetrics().horizontalAdvance(m_memory);
            painter.drawText(QRect(right - memoryWidth, 0, memoryWidth, height()), Qt::AlignVCenter, m_memory);
            right -= memoryWidth + 8;
        }
        const int left = 48;
        const int textWidth = std::max(0, right - left);
        const auto line = [&](const QString& text, const QFont& font, const QColor& color, int top, int bottom)
        {
            painter.setFont(font);
            painter.setPen(color);
            painter.drawText(QRect(left, top, textWidth, bottom - top), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                             painter.fontMetrics().elidedText(text, Qt::ElideRight, textWidth));
        };
        line(format::singleLine(m_row.service.name), theme::font(0.96, QFont::DemiBold), theme::Bright, 6, 27);
        line(m_state, theme::font(0.82), m_stateColor, 26, 44);
        if (hasFocus()) { theme::paintFocusRing(painter, area, 13.0); }
    }

private:
    ServiceRow m_row;
    QString m_state;
    QString m_memory;
    QColor m_stateColor;
    bool m_active = false;
    bool m_dimmed = false;
};

/** "Installed   2.0.0": a caption with its value on the right. */
QLabel* addSummary(QVBoxLayout* column, const QString& caption, QWidget* parent)
{
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 5, 0, 5);
    row->setSpacing(12);
    row->addWidget(makeLabel(caption, 0.94, theme::TextMuted, parent), 0, Qt::AlignTop);
    QLabel* value = makeLabel(QString(), 0.94, theme::Bright, parent, QFont::DemiBold);
    value->setAlignment(Qt::AlignRight | Qt::AlignTop);
    value->setWordWrap(true);
    row->addWidget(value, 1);
    column->addLayout(row);
    return value;
}

void addSubheading(QVBoxLayout* column, const QString& text, QWidget* parent)
{
    column->addSpacing(14);
    column->addWidget(makeEyebrow(text, theme::TextFaint, parent));
    column->addSpacing(2);
}

/** A thin line between two setting rows. */
QWidget* makeDivider(QWidget* parent)
{
    auto* line = new QWidget(parent);
    line->setFixedHeight(1);
    line->setAutoFillBackground(true);
    QPalette palette = line->palette();
    palette.setColor(QPalette::Window, QColor(0x1a, 0x25, 0x38));
    line->setPalette(palette);
    return line;
}

Switch* addToggle(QVBoxLayout* column, const QString& label, const QString& hint, QWidget* parent, SettingRow** row = nullptr)
{
    auto* setting = new SettingRow(label, hint, parent);
    auto* toggle = new Switch(label, setting);
    setting->setControl(toggle);
    column->addWidget(setting);
    if (row) { *row = setting; }
    return toggle;
}

void setChecked(Switch* toggle, bool checked)
{
    if (toggle->isChecked() == checked) { return; }
    const QSignalBlocker quiet(toggle);
    toggle->setChecked(checked);
}

/** A spin box that never changes because the panel around it scrolled. */
class QuietSpinBox : public QSpinBox
{
public:
    using QSpinBox::QSpinBox;

protected:
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }

    /** Numbers out of range may be typed and end up at the nearest limit; Qt would swallow the last digit instead. */
    QValidator::State validate(QString& input, int& position) const override
    {
        const QValidator::State state = QSpinBox::validate(input, position);
        bool isNumber = false;
        const int number = digits(input).toInt(&isNumber);
        return state == QValidator::Invalid && isNumber && number >= 0 && number < 100000 ? QValidator::Intermediate : state;
    }

    void fixup(QString& input) const override
    {
        bool isNumber = false;
        const int number = digits(input).toInt(&isNumber);
        input = QString::number(isNumber ? qBound(minimum(), number, maximum()) : value()) + suffix();
    }

private:
    QString digits(const QString& input) const { return QString(input).remove(suffix()).trimmed(); }
};

} // namespace

/** One app in the list, with "sleep" or "Restore" beside it. */
class AppRow : public QWidget
{
public:
    AppRow(HubActions& actions, const Service& service, QWidget* parent)
        : QWidget(parent), m_id(service.id), m_enabled(service.enabled)
    {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);
        m_button = new AppButton(this);
        row->addWidget(m_button, 1);
        if (m_enabled)
        {
            m_side = new IconButton(Glyph::Moon, QString(), QString(), { 30, 30 }, this, IconButton::Look::Outlined);
            QSizePolicy policy = m_side->sizePolicy();
            policy.setRetainSizeWhenHidden(true); // Rows line up whether or not their app can sleep.
            m_side->setSizePolicy(policy);
            connect(m_button, &QPushButton::clicked, this, [this, &actions] { actions.selectService(m_id); });
            connect(m_side, &QPushButton::clicked, this, [this, &actions] { actions.sleepService(m_id); });
        }
        else
        {
            m_button->setFocusPolicy(Qt::NoFocus);
            m_button->setAttribute(Qt::WA_TransparentForMouseEvents);
            m_side = makeButton(QStringLiteral("Restore"), "compact", this);
            connect(m_side, &QPushButton::clicked, this, [this, &actions] { actions.setServiceEnabled(m_id, true); });
        }
        row->addWidget(m_side);
    }

    QString id() const { return m_id; }
    bool isEnabledApp() const { return m_enabled; }

    void render(const ServiceRow& row, const Settings& settings, bool active)
    {
        m_button->render(row, m_enabled ? format::stateLabel(row, settings) : QStringLiteral("Hidden"), active);
        const QString name = format::singleLine(row.service.name, 80);
        const QString label = m_enabled ? QStringLiteral("Put ") + name + QStringLiteral(" to sleep") : QStringLiteral("Restore ") + name;
        if (m_side->accessibleName() != label)
        {
            m_side->setAccessibleName(label);
            if (m_enabled) { m_side->setToolTip(format::toolTip(label + QStringLiteral(" (frees memory, pauses alerts)"))); }
        }
        if (!m_enabled) { return; }
        const bool sleepable = row.state.hasView && !active;
        if (m_side->isVisibleTo(this) != sleepable) { m_side->setVisible(sleepable); }
    }

private:
    QString m_id;
    bool m_enabled;
    AppButton* m_button; // Children, owned by Qt's parent link.
    QPushButton* m_side;
};

Sidebar::Sidebar(HubActions& actions, QWidget* parent) : QScrollArea(parent), m_actions(actions)
{
    setObjectName(QStringLiteral("sidebar"));
    setAccessibleName(QStringLiteral("Settings"));
    setFixedWidth(theme::SidebarWidth);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWidgetResizable(true);
    verticalScrollBar()->setSingleStep(24);

    auto* content = new QWidget(this);
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(12, 14, 4, 18); // The scroll bar adds the rest on the right.
    column->setSpacing(12);
    buildThisApp(column);
    buildApps(column);
    buildSettings(column);
    column->addStretch(1);
    setWidget(content);
    content->setAutoFillBackground(false); // setWidget() switches it on; the window's own background must show through.
}

const ServiceRow* Sidebar::active() const
{
    const ServiceRow* row = m_snapshot.find(m_snapshot.activeId);
    return row && row->service.enabled ? row : nullptr;
}

void Sidebar::change(const std::function<void(Settings&)>& edit)
{
    Settings settings = m_snapshot.settings;
    edit(settings);
    m_actions.changeSettings(settings);
}

void Sidebar::move(int direction)
{
    if (const auto order = format::moveAmongVisible(m_snapshot.services, m_snapshot.activeId, direction))
    {
        m_actions.reorderServices(*order);
    }
}

void Sidebar::buildThisApp(QVBoxLayout* column)
{
    auto* section = new Card(SectionFill, theme::withAlpha(theme::Line, 31), 18.0, this);
    auto* outer = new QVBoxLayout(section);
    outer->setContentsMargins(15, 14, 15, 14);
    outer->setSpacing(0);

    auto* heading = new QHBoxLayout;
    heading->setSpacing(10);
    heading->addWidget(makeEyebrow(QStringLiteral("This app"), theme::Accent, section));
    heading->addStretch(1);
    m_chip = new ElidedLabel(0.8, theme::TextMuted, section);
    m_chip->setMaximumWidth(175);
    heading->addWidget(m_chip, 0, Qt::AlignRight);
    outer->addLayout(heading);
    outer->addSpacing(12);

    m_noApp = makeLabel(QStringLiteral("No app is selected. Pick one from the rail or add a new one."), 0.88,
                        QColor(0x8e, 0xa2, 0xbd), section);
    m_noApp->setWordWrap(true);
    outer->addWidget(m_noApp);

    m_appContent = new QWidget(section);
    outer->addWidget(m_appContent);
    auto* body = new QVBoxLayout(m_appContent);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);

    auto* identity = new QHBoxLayout;
    identity->setSpacing(14);
    m_picture = new ServicePicture(56, m_appContent);
    identity->addWidget(m_picture, 0, Qt::AlignVCenter);
    auto* copy = new QVBoxLayout;
    copy->setSpacing(3);
    m_name = makeLabel(QString(), 1.4, theme::Text, m_appContent, QFont::DemiBold);
    m_name->setWordWrap(true);
    m_address = new ElidedLabel(0.88, AddressColor, m_appContent);
    copy->addStretch(1);
    copy->addWidget(m_name);
    copy->addWidget(m_address);
    copy->addStretch(1);
    identity->addLayout(copy, 1);
    body->addLayout(identity);
    body->addSpacing(14);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(7);
    QPushButton* refresh = makeButton(QStringLiteral("Refresh"), "ghost", m_appContent);
    QPushButton* edit = makeButton(QStringLiteral("Edit"), "ghost", m_appContent);
    QPushButton* browser = makeButton(QStringLiteral("Open in browser"), "ghost", m_appContent);
    connect(refresh, &QPushButton::clicked, this, [this] { m_actions.reload(false); });
    connect(edit, &QPushButton::clicked, this, [this] { emit editRequested(m_snapshot.activeId); });
    connect(browser, &QPushButton::clicked, this, [this] { m_actions.openInBrowser(m_snapshot.activeId); });
    buttons->addWidget(refresh);
    buttons->addWidget(edit);
    buttons->addWidget(browser);
    buttons->addStretch(1);
    body->addLayout(buttons);
    body->addSpacing(12);

    auto* metric = new Card(QColor(0x10, 0x1a, 0x2e), QColor(), 13.0, m_appContent);
    auto* metricRow = new QHBoxLayout(metric);
    metricRow->setContentsMargins(13, 10, 13, 10);
    metricRow->addWidget(makeEyebrow(QStringLiteral("Memory"), theme::TextFaint, metric));
    metricRow->addStretch(1);
    m_memory = makeLabel(QString(), 1.05, theme::Bright, metric, QFont::DemiBold);
    metricRow->addWidget(m_memory);
    body->addWidget(metric);
    body->addSpacing(6);

    auto* sleepRow = new SettingRow(QStringLiteral("Sleep now"),
                                    QStringLiteral("Frees its memory. Alerts pause until you open it again."), m_appContent);
    // The selected app never sleeps, so this row only explains where the working control is.
    m_sleepHolder = new QWidget(sleepRow);
    auto* holderLayout = new QHBoxLayout(m_sleepHolder);
    holderLayout->setContentsMargins(0, 0, 0, 0);
    QPushButton* sleep = makeButton(QStringLiteral("Sleep now"), "compact", m_sleepHolder);
    sleep->setEnabled(false);
    sleep->setAttribute(Qt::WA_TransparentForMouseEvents);
    holderLayout->addWidget(sleep);
    sleepRow->setControl(m_sleepHolder);
    body->addWidget(sleepRow);
    body->addWidget(makeDivider(m_appContent));

    m_keepAlive = addToggle(body, QStringLiteral("Keep alive in background"), QStringLiteral("Stays connected for live alerts."),
                            m_appContent, &m_keepAliveRow);
    connect(m_keepAlive, &QCheckBox::clicked, this, [this](bool checked) { m_actions.setKeepAlive(m_snapshot.activeId, checked); });
    body->addWidget(makeDivider(m_appContent));

    auto* zoomRow = new SettingRow(QStringLiteral("Page zoom"), QString(), m_appContent);
    m_zoom = new ZoomControl(zoomRow);
    zoomRow->setControl(m_zoom);
    connect(m_zoom, &ZoomControl::zoomRequested, this, [this](double factor) { m_actions.setZoom(m_snapshot.activeId, factor); });
    body->addWidget(zoomRow);
    body->addWidget(makeDivider(m_appContent));

    const auto changeNotifications = [this](bool NotificationSettings::* field, bool value)
    {
        const ServiceRow* row = active();
        if (!row) { return; }
        NotificationSettings settings = row->service.notifications;
        settings.*field = value;
        m_actions.setServiceNotifications(m_snapshot.activeId, settings);
    };
    m_alerts = addToggle(body, QStringLiteral("Desktop alerts"), QStringLiteral("Show a notification when this app sends one."), m_appContent);
    connect(m_alerts, &QCheckBox::clicked, this,
            [changeNotifications](bool checked) { changeNotifications(&NotificationSettings::desktopEnabled, checked); });
    body->addWidget(makeDivider(m_appContent));
    m_badge = addToggle(body, QStringLiteral("Unread badge"), QStringLiteral("Read the unread count from the page title."), m_appContent);
    connect(m_badge, &QCheckBox::clicked, this,
            [changeNotifications](bool checked) { changeNotifications(&NotificationSettings::badgeEnabled, checked); });
    body->addWidget(makeDivider(m_appContent));
    body->addSpacing(12);

    auto* order = new QHBoxLayout;
    order->setSpacing(7);
    m_up = makeButton(QStringLiteral("Move up"), "ghost", m_appContent);
    m_down = makeButton(QStringLiteral("Move down"), "ghost", m_appContent);
    connect(m_up, &QPushButton::clicked, this, [this] { move(-1); });
    connect(m_down, &QPushButton::clicked, this, [this] { move(1); });
    order->addWidget(m_up);
    order->addWidget(m_down);
    order->addStretch(1);
    body->addLayout(order);
    body->addSpacing(8);

    auto* last = new QHBoxLayout;
    last->setSpacing(7);
    QPushButton* test = makeButton(QStringLiteral("Send test alert"), "link", m_appContent);
    connect(test, &QPushButton::clicked, this, [this] { m_actions.sendTestAlert(m_snapshot.activeId); });
    m_remove = makeButton(QStringLiteral("Remove app"), "danger", m_appContent);
    connect(m_remove, &QPushButton::clicked, this, [this]
    {
        const ServiceRow* row = active();
        if (!row) { return; }
        const Service service = row->service;
        if (service.builtIn) { hideService(m_actions, service); }
        else { askToRemove(window(), m_actions, service); }
    });
    last->addWidget(test);
    last->addStretch(1);
    last->addWidget(m_remove);
    body->addLayout(last);
    column->addWidget(section);
}

void Sidebar::buildApps(QVBoxLayout* column)
{
    auto* section = new Card(SectionFill, theme::withAlpha(theme::Line, 31), 18.0, this);
    auto* outer = new QVBoxLayout(section);
    outer->setContentsMargins(12, 14, 12, 12);
    outer->setSpacing(0);
    auto* heading = new QHBoxLayout;
    heading->setContentsMargins(3, 0, 3, 0);
    heading->addWidget(makeEyebrow(QStringLiteral("Apps"), theme::Accent, section));
    heading->addStretch(1);
    m_count = makeLabel(QString(), 0.85, theme::TextFaint, section);
    heading->addWidget(m_count);
    outer->addLayout(heading);
    outer->addSpacing(11);
    m_noneVisible = makeLabel(QStringLiteral("No apps are shown. Add one with the + button or restore a hidden app."), 0.88,
                              QColor(0x8e, 0xa2, 0xbd), section);
    m_noneVisible->setWordWrap(true);
    outer->addWidget(m_noneVisible);
    m_visibleRows = new QVBoxLayout;
    m_visibleRows->setSpacing(6);
    outer->addLayout(m_visibleRows);
    m_hiddenTitle = makeEyebrow(QStringLiteral("Hidden on this device"), theme::TextFaint, section);
    m_hiddenTitle->setContentsMargins(3, 14, 3, 8);
    outer->addWidget(m_hiddenTitle);
    m_hiddenRows = new QVBoxLayout;
    m_hiddenRows->setSpacing(6);
    outer->addLayout(m_hiddenRows);
    column->addWidget(section);
}

void Sidebar::buildSettings(QVBoxLayout* column)
{
    auto* section = new Card(SectionFill, theme::withAlpha(theme::Line, 31), 18.0, this);
    auto* outer = new QVBoxLayout(section);
    outer->setContentsMargins(15, 14, 15, 14);
    outer->setSpacing(0);
    outer->addWidget(makeEyebrow(QStringLiteral("Settings"), theme::Accent, section));

    addSubheading(outer, QStringLiteral("Memory"), section);
    outer->addSpacing(4);
    QLinearGradient blue(0, 0, 1, 1);
    blue.setCoordinateMode(QGradient::ObjectMode);
    blue.setColorAt(0.0, QColor(0x0c, 0x30, 0x4a));
    blue.setColorAt(1.0, QColor(0x10, 0x1f, 0x42));
    auto* card = new Card(blue, QColor(0x2a, 0x4d, 0x66), 14.0, section);
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(15, 12, 15, 13);
    cardLayout->setSpacing(1);
    cardLayout->addWidget(makeLabel(QStringLiteral("Comms Hub is using"), 0.88, QColor(0xba, 0xe6, 0xfd), card));
    m_total = makeLabel(QString(), 2.0, theme::Bright, card, QFont::Bold);
    m_totalDetail = makeLabel(QString(), 0.85, QColor(0xa5, 0xc4, 0xe4), card);
    m_totalDetail->setWordWrap(true);
    cardLayout->addWidget(m_total);
    cardLayout->addWidget(m_totalDetail);
    outer->addWidget(card);
    outer->addSpacing(4);

    m_memorySaver = addToggle(outer, QStringLiteral("Memory saver"),
        QStringLiteral("Puts apps you aren't using to sleep. Sleeping apps keep their sign-in but pause alerts."), section);
    connect(m_memorySaver, &QCheckBox::clicked, this,
            [this](bool checked) { change([checked](Settings& settings) { settings.memorySaver = checked; }); });
    outer->addWidget(makeDivider(section));
    m_sleepAfterRow = new SettingRow(QStringLiteral("Sleep after"),
        QStringLiteral("Open, kept-alive, and busy apps (calls, drafts) stay awake."), section);
    m_sleepAfter = new Select(m_sleepAfterRow);
    for (const int minutes : SleepChoices) { m_sleepAfter->addItem(QStringLiteral("%1 min").arg(minutes), minutes); }
    m_sleepAfterRow->setControl(m_sleepAfter);
    connect(m_sleepAfter, &QComboBox::activated, this, [this](int index)
    {
        const int minutes = m_sleepAfter->itemData(index).toInt();
        change([minutes](Settings& settings) { settings.sleepAfterMinutes = minutes; });
    });
    outer->addWidget(m_sleepAfterRow);

    addSubheading(outer, QStringLiteral("Notifications"), section);
    m_notifications = addToggle(outer, QStringLiteral("Desktop notifications"),
                                QStringLiteral("Master switch for every app's desktop alerts."), section);
    connect(m_notifications, &QCheckBox::clicked, this,
            [this](bool checked) { change([checked](Settings& settings) { settings.notificationsEnabled = checked; }); });

    addSubheading(outer, QStringLiteral("Window & startup"), section);
    m_closeToTray = addToggle(outer, QStringLiteral("Keep running in tray when closed"),
                              QStringLiteral("Closing the window hides Comms Hub instead of quitting."), section);
    connect(m_closeToTray, &QCheckBox::clicked, this,
            [this](bool checked) { change([checked](Settings& settings) { settings.closeToTray = checked; }); });
    outer->addWidget(makeDivider(section));
    m_autostart = addToggle(outer, QStringLiteral("Launch at login"), QString(), section, &m_autostartRow);
    connect(m_autostart, &QCheckBox::clicked, this,
            [this](bool checked) { change([checked](Settings& settings) { settings.launchAtLogin = checked; }); });
    outer->addWidget(makeDivider(section));
    m_startMinimized = addToggle(outer, QStringLiteral("Start minimized"), QStringLiteral("Start in the tray."), section);
    connect(m_startMinimized, &QCheckBox::clicked, this,
            [this](bool checked) { change([checked](Settings& settings) { settings.startMinimized = checked; }); });
    outer->addWidget(makeDivider(section));
    m_askWhereToSave = addToggle(outer, QStringLiteral("Ask where to save downloads"),
                                 QStringLiteral("Off: downloads go straight to your Downloads folder."), section);
    connect(m_askWhereToSave, &QCheckBox::clicked, this,
            [this](bool checked) { change([checked](Settings& settings) { settings.askWhereToSave = checked; }); });

    addSubheading(outer, QStringLiteral("Dock"), section);
    m_dockHeightRow = new SettingRow(QStringLiteral("Dock height"),
        QStringLiteral("%1–%2 px. Drag the bubble edges to resize its page.")
            .arg(format::DockHeightMinimum).arg(format::DockHeightMaximum), section);
    m_dockHeight = new QuietSpinBox(m_dockHeightRow);
    m_dockHeight->setRange(format::DockHeightMinimum, format::DockHeightMaximum);
    m_dockHeight->setSingleStep(10);
    m_dockHeight->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_dockHeight->setCorrectionMode(QAbstractSpinBox::CorrectToNearestValue);
    m_dockHeight->setKeyboardTracking(false); // Commit on Enter or when the field is left, not per digit.
    m_dockHeight->setAlignment(Qt::AlignRight);
    m_dockHeight->setFixedWidth(76);
    m_dockHeightRow->setControl(m_dockHeight);
    connect(m_dockHeight, &QSpinBox::valueChanged, this, [this](int height)
    {
        if (height != m_snapshot.settings.dockHeight) { change([height](Settings& settings) { settings.dockHeight = height; }); }
    });
    outer->addWidget(m_dockHeightRow);
    m_dockNote = makeLabel(QString(), 0.9, QColor(0xdb, 0xea, 0xfe), section);
    m_dockNote->setWordWrap(true);
    m_dockNote->setContentsMargins(0, 6, 0, 6);
    outer->addWidget(m_dockNote);

    addSubheading(outer, QStringLiteral("Updates"), section);
    m_installed = addSummary(outer, QStringLiteral("Installed"), section);
    m_engine = addSummary(outer, QStringLiteral("Web engine"), section);
    m_updateStatus = addSummary(outer, QStringLiteral("Status"), section);
    m_updateMessage = makeLabel(QString(), 0.85, QColor(0x8e, 0xa2, 0xbd), section);
    m_updateMessage->setWordWrap(true);
    outer->addWidget(m_updateMessage);
    outer->addSpacing(8);
    auto* updateButtons = new QHBoxLayout;
    updateButtons->setSpacing(8);
    m_check = makeButton(QStringLiteral("Check for updates"), "ghost", section);
    connect(m_check, &QPushButton::clicked, this, [this] { m_actions.checkForUpdates(); });
    m_openUpdate = makeButton(QStringLiteral("Open release"), "secondary", section);
    connect(m_openUpdate, &QPushButton::clicked, this, [this] { m_actions.openUpdatePage(); });
    updateButtons->addWidget(m_check);
    updateButtons->addWidget(m_openUpdate);
    updateButtons->addStretch(1);
    outer->addLayout(updateButtons);
    column->addWidget(section);
}

void Sidebar::render(const HubSnapshot& snapshot)
{
    m_snapshot = snapshot;
    renderThisApp();
    renderApps();
    renderSettings();
    // Large system fonts may need more room; without it the controls would be cut off.
    const int needed = widget()->minimumSizeHint().width() + verticalScrollBar()->sizeHint().width();
    setFixedWidth(std::clamp(needed, theme::SidebarWidth, WidthMaximum));
}

void Sidebar::renderThisApp()
{
    const ServiceRow* row = active();
    m_noApp->setVisible(!row);
    m_appContent->setVisible(row);
    m_chip->setVisible(row);
    if (!row) { return; }
    const Service& service = row->service;
    const format::Condition condition = format::condition(*row);
    const bool loaded = row->state.hasView;
    m_chip->setText(format::stateLabel(*row, m_snapshot.settings));
    m_chip->setColor(toneColor(format::tone(condition)));
    m_picture->setService(service, condition == format::Condition::Asleep);
    m_name->setText(format::singleLine(service.name));
    // Where the page is, not where it was meant to be.
    const bool moved = !row->pageOrigin.host().isEmpty() && row->pageOrigin.host() != service.url.host();
    m_address->setText(row->pageIsForeign ? QStringLiteral("Now on ") + format::shortHost(row->pageOrigin, 22)
                       : moved            ? format::shortHost(row->pageOrigin, 28)
                                          : service.url.toDisplayString());
    m_address->setColor(row->pageIsForeign ? theme::Warn : AddressColor);
    m_memory->setText(loaded ? format::memory(row->memoryBytes) : QStringLiteral("Not loaded"));
    const QString why = loaded
        ? QStringLiteral("This is the app you're viewing. Switch to another app first, or use Sleep in the Apps list or the rail's right-click menu.")
        : QStringLiteral("This app isn't loaded, so there's nothing to free.");
    if (m_sleepHolder->toolTip() != why) { m_sleepHolder->setToolTip(why); }
    m_keepAliveRow->setHint(row->state.signedOut ? QStringLiteral("Signed out: no alerts until you sign in.")
                            : format::hasReminders(service) ? QStringLiteral("Without this, reminders wait while the app sleeps.")
                            : loaded || row->state.manuallySlept ? QStringLiteral("Stays connected for live alerts.")
                                                                 : QStringLiteral("Stays connected for live alerts once opened."));
    setChecked(m_keepAlive, service.keepAlive);
    m_zoom->setZoom(service.zoom);
    setChecked(m_alerts, service.notifications.desktopEnabled);
    setChecked(m_badge, service.notifications.badgeEnabled);
    const QStringList visible = format::enabledIds(m_snapshot.services);
    m_up->setEnabled(visible.first() != service.id);
    m_down->setEnabled(visible.last() != service.id);
    const QString removal = service.builtIn ? QStringLiteral("Hide on this device") : QStringLiteral("Remove app");
    if (m_remove->text() != removal) { m_remove->setText(removal); }
}

void Sidebar::renderApps()
{
    QVector<const ServiceRow*> wanted;
    for (const bool enabled : { true, false })
    {
        for (const ServiceRow& row : std::as_const(m_snapshot.services))
        {
            if (row.service.enabled == enabled) { wanted.append(&row); }
        }
    }
    const auto matches = [](const AppRow* row, const ServiceRow* entry)
    {
        return row->id() == entry->service.id && row->isEnabledApp() == entry->service.enabled;
    };
    const bool same = std::equal(m_rows.begin(), m_rows.end(), wanted.begin(), wanted.end(), matches);
    if (!same)
    {
        // Order or visibility changed: keep the rows that still fit, add the missing ones, and lay them out again.
        QVector<AppRow*> next;
        for (const ServiceRow* entry : std::as_const(wanted))
        {
            const auto found = std::find_if(m_rows.begin(), m_rows.end(), [&](const AppRow* row) { return matches(row, entry); });
            if (found == m_rows.end())
            {
                next.append(new AppRow(m_actions, entry->service, m_count->parentWidget()));
                continue;
            }
            next.append(*found);
            m_rows.erase(found);
        }
        for (AppRow* gone : std::as_const(m_rows))
        {
            gone->hide();
            gone->deleteLater(); // Its own button may have caused this.
        }
        m_rows = std::move(next);
        for (AppRow* row : std::as_const(m_rows))
        {
            QVBoxLayout* rows = row->isEnabledApp() ? m_visibleRows : m_hiddenRows;
            rows->removeWidget(row);
            rows->addWidget(row);
        }
    }
    for (qsizetype index = 0; index < m_rows.size(); ++index)
    {
        const ServiceRow& entry = *wanted.at(index);
        m_rows.at(index)->render(entry, m_snapshot.settings, entry.service.id == m_snapshot.activeId);
    }
    const qsizetype visible = format::enabledIds(m_snapshot.services).size();
    m_count->setText(QString::number(visible));
    m_noneVisible->setVisible(visible == 0);
    m_hiddenTitle->setVisible(visible < m_snapshot.services.size());
}

void Sidebar::renderSettings()
{
    const Settings& settings = m_snapshot.settings;
    const qint64 total = m_snapshot.totalMemoryBytes;
    const qint64 shell = m_snapshot.shellMemoryBytes;
    m_total->setText(total >= 0 ? format::memory(total) : QStringLiteral("Measuring…"));
    const bool detailed = total >= 0 && shell >= 0;
    if (detailed)
    {
        m_totalDetail->setText(QStringLiteral("%1 in apps · %2 for Comms Hub itself")
                                   .arg(format::memory(std::max<qint64>(0, total - shell)), format::memory(shell)));
    }
    m_totalDetail->setVisible(detailed);

    setChecked(m_memorySaver, settings.memorySaver);
    m_sleepAfterRow->setEnabled(settings.memorySaver);
    int choice = m_sleepAfter->findData(settings.sleepAfterMinutes);
    if (choice < 0) { choice = m_sleepAfter->findData(10); }
    if (m_sleepAfter->currentIndex() != choice) { m_sleepAfter->setCurrentIndex(choice); }
    setChecked(m_notifications, settings.notificationsEnabled);
    setChecked(m_closeToTray, settings.closeToTray);
    setChecked(m_autostart, settings.launchAtLogin);
    m_autostartRow->setEnabled(m_snapshot.autostartSupported);
    m_autostartRow->setHint(m_snapshot.autostartSupported ? QString() : QStringLiteral("Not available on this system."));
    setChecked(m_startMinimized, settings.startMinimized);
    setChecked(m_askWhereToSave, settings.askWhereToSave);

    m_dockHeightRow->setVisible(m_snapshot.dockSupported);
    m_dockNote->setVisible(!m_snapshot.dockSupported);
    if (!m_snapshot.dockSupported)
    {
        m_dockNote->setText(m_snapshot.dockUnavailableReason.isEmpty()
                                ? QStringLiteral("The floating dock is not available on this desktop. Use the full window.")
                                : m_snapshot.dockUnavailableReason);
    }
    if (!m_dockHeight->hasFocus() && m_dockHeight->value() != settings.dockHeight)
    {
        const QSignalBlocker quiet(m_dockHeight);
        m_dockHeight->setValue(settings.dockHeight);
    }

    const UpdateInfo& update = m_snapshot.update;
    const bool checking = update.status == UpdateInfo::Status::Checking;
    QString status = QStringLiteral("Not checked yet");
    QColor color = theme::Bright;
    switch (update.status)
    {
    case UpdateInfo::Status::NotChecked: break;
    case UpdateInfo::Status::Checking: status = QStringLiteral("Checking…"); break;
    case UpdateInfo::Status::UpToDate: status = QStringLiteral("Up to date"); break;
    case UpdateInfo::Status::Available:
        status = QStringLiteral("Update ") + format::singleLine(update.latestVersion, 40) + QStringLiteral(" available");
        color = theme::Ok;
        break;
    case UpdateInfo::Status::Failed:
        status = QStringLiteral("Check failed");
        color = theme::Error;
        break;
    }
    m_installed->setText(m_snapshot.version.isEmpty() ? QStringLiteral("—") : m_snapshot.version);
    m_engine->setText(m_snapshot.engine.isEmpty() ? QStringLiteral("—") : m_snapshot.engine);
    m_updateStatus->setText(status);
    setColor(m_updateStatus, color);
    const QString message = checking ? QString() : format::singleLine(update.message);
    m_updateMessage->setText(message);
    m_updateMessage->setVisible(!message.isEmpty());
    const QString checkText = checking ? QStringLiteral("Checking…") : QStringLiteral("Check for updates");
    if (m_check->text() != checkText) { m_check->setText(checkText); }
    m_check->setEnabled(!checking);
    m_openUpdate->setVisible(update.status == UpdateInfo::Status::Available);
}

} // namespace hub
