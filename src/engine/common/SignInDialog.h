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
        bool isForWindows = false; ///< It wants an account of Windows (NTLM or Negotiate), as servers of a company do.
    };

    SignInDialog(const Question& question, QWidget* parent);

    QString user() const { return m_user.text(); }
    QString password() const { return m_password.text(); }

    /** For an engine that waits for the answer inside its question. Runs the dialog and fills in the answer, or clears it, which cancels the sign-in. Nothing is ever remembered. */
    static void ask(const Question& question, QAuthenticator& answer, QWidget& parent);

private:
    QLineEdit m_user;
    QLineEdit m_password;
};

} // namespace hub
