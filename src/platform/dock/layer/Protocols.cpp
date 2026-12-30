/**
 * @file Protocols.cpp
 * @brief The tables of the protocols, which wayland-scanner writes from the .xml files beside this one.
 *
 * It writes C. As a part of this file they need no second compiler. The headers come first: they give the tables a name that
 * other files can use. xdg-shell is here only because a menu above a layer window is one of its popups.
 */
#include "Protocols.h"

#include "wlr-foreign-toplevel-management-unstable-v1-code.h"
#include "wlr-layer-shell-unstable-v1-code.h"
#include "xdg-activation-v1-code.h"
#include "xdg-shell-code.h"
