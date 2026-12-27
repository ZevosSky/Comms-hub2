/**
 * @file Protocols.h
 * @brief wlr-layer-shell and xdg-shell as wayland-scanner writes them.
 */
#pragma once

#include <wayland-client.h>

#define namespace scope                                     // The name of an argument, which C++ does not allow.
#include "wlr-layer-shell-unstable-v1-client.h"
#undef namespace
#include "xdg-shell-client.h"
