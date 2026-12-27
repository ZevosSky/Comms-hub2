/**
 * @file SignInDialog.h
 * @brief Asks for the user name and password a server or proxy wants (HTTP authentication).
 */
#pragma once

#include "boxes/Box.h"

#include <QLineEdit>

class QAuthenticator;

namespace hub
{

class SignInDialog final : public Box
{
    Q_OBJECT

public:
    struct Question
    {
        QString serviceName;
        QString host;           ///< Who gets the password. Always shown.
        bool isProxy = false;
        bool isEncrypted = true;
    };

    SignInDialog(const Question& question, QWidget* parent);

    /** Runs the dialog and fills in the answer, or clears it, which cancels the sign-in. Nothing is ever remembered. */
    static void ask(const Question& question, QAuthenticator& answer, QWidget& parent);

private:
    QLineEdit m_user;
    QLineEdit m_password;
};

} // namespace hub
