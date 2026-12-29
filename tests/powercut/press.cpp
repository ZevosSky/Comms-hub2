/**
 * @file press.cpp
 * @brief Presses "Encrypt sign-ins" in the settings of a Comms Hub that runs without a screen, and answers what it asks. For app_test.py.
 *
 * A plugin of Qt's own kind, because then the program is the one that everybody has: QT_QPA_GENERIC_PLUGINS=powercutpress loads it. It waits for a
 * file that POWERCUT_PRESS names and that says "on" or "off". When the question has been answered the file goes.
 */
#include <QAbstractButton>
#include <QApplication>
#include <QFile>
#include <QGenericPlugin>
#include <QKeyEvent>
#include <QPointer>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace
{

QAbstractButton* buttonNamed(const QString& name)
{
    for (QWidget* const window : QApplication::topLevelWidgets())
    {
        for (QAbstractButton* const button : window->findChildren<QAbstractButton*>())
        {
            if (button->isVisible() && (button->text() == name || button->accessibleName() == name)) { return button; }
        }
    }
    return nullptr;
}

/** As a click: not from in here, where a box that it opens would keep the timer waiting. */
bool press(QAbstractButton* button)
{
    if (!button || !button->isEnabled()) { return false; }
    QMetaObject::invokeMethod(button, [button = QPointer<QAbstractButton>(button)] { if (button) { button->click(); } }, Qt::QueuedConnection);
    return true;
}

void openSettings()
{
    for (QWidget* const window : QApplication::topLevelWidgets())
    {
        if (!window->isVisible() || !QString::fromLatin1(window->metaObject()->className()).contains("MainWindow"_L1)) { continue; }
        for (const QEvent::Type what : { QEvent::KeyPress, QEvent::KeyRelease })
        {
            QKeyEvent event(what, Qt::Key_Comma, Qt::ControlModifier);
            QApplication::sendEvent(window, &event);
        }
        return;
    }
}

} // namespace

class Presser : public QTimer
{
    Q_OBJECT

public:
    Presser()
    {
        connect(this, &QTimer::timeout, this, &Presser::look);
        start(100);
    }

private:
    void look()
    {
        // A computer that was slow with the key asks once more.
        if (QApplication::activeModalWidget() && press(buttonNamed(u"Restart"_s))) { return; }
        QFile file(qEnvironmentVariable("POWERCUT_PRESS"));
        if (!file.open(QIODevice::ReadOnly)) { return; }
        const bool on = file.readAll().trimmed() == "on";
        if (press(buttonNamed(on ? u"Encrypt"_s : u"Stop encrypting"_s))) { file.remove(); return; }
        if (++m_looks % 12 != 1 || QApplication::activeModalWidget()) { return; } // Its rows are still on their way in, and take no press.
        QAbstractButton* const button = buttonNamed(u"Encrypt sign-ins (trial)"_s);
        if (!button) { openSettings(); }
        else if (button->isChecked() != on) { press(button); }
    }

    int m_looks = 0;
};

class PresserPlugin : public QGenericPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QGenericPluginFactoryInterface_iid FILE "press.json")

public:
    QObject* create(const QString&, const QString&) override { return new Presser; }
};

#include "press.moc"
