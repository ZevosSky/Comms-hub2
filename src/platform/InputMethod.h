/**
 * @file InputMethod.h
 * @brief fcitx, the input method, where the Qt in use has no part for it, as the one in the bundle. Linux only.
 */
#pragma once

#include <QByteArray>
#include <QStringList>

namespace hub
{

/**
 * What QT_IM_MODULES has to be for fcitx, or empty when there is nothing to do. The part of fcitx fits only the Qt it was built
 * for. But fcitx also understands what Qt has for ibus, if that comes through the portal. `wanted` is what the user's session
 * asks for, `folders` are those of Qt's plug-ins.
 */
QByteArray inputMethodsFor(const QByteArray& wanted, const QStringList& folders);

/** Lets a QApplication that is made during its life find fcitx. The environment is as it was afterwards: other programs inherit it. */
class InputMethodForStart
{
public:
    InputMethodForStart();
    ~InputMethodForStart();
    Q_DISABLE_COPY_MOVE(InputMethodForStart)

private:
    QByteArray m_modules;      ///< What was there before.
    bool m_changed = false;
};

} // namespace hub
