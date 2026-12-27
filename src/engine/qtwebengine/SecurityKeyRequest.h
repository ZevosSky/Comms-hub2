/**
 * @file SecurityKeyRequest.h
 * @brief A page asks for a security key: the box for it, and its answers back to the engine.
 */
#pragma once

#include <QString>

class QWebEngineWebAuthUxRequest;
class QWidget;

namespace hub
{

/** The box goes when the request ends, and the request when the box is closed. `parent` owns the box. */
void showSecurityKeyBox(QWebEngineWebAuthUxRequest& request, const QString& serviceName, QWidget& parent);

} // namespace hub
