/**
 * @file Protocols.h
 * @brief wlr-layer-shell, wlr-foreign-toplevel-management, xdg-activation and xdg-shell as wayland-scanner writes them.
 */
#pragma once

#include <wayland-client.h>

#define namespace scope                                     // The name of an argument, which C++ does not allow.
#include "wlr-layer-shell-unstable-v1-client.h"
#undef namespace
#include "wlr-foreign-toplevel-management-unstable-v1-client.h"
#include "xdg-activation-v1-client.h"
#include "xdg-shell-client.h"
