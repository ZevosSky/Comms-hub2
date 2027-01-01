/**
 * @file GraphicsCard.h
 * @brief --no-gpu: pages, and on Linux the windows as well, are drawn by the processor.
 *
 * For a driver that makes trouble, and to measure what the graphics card costs in memory. Not the better way as a rule: pictures then lie in
 * ordinary memory, two as large as the page for every app that is awake, and the processor has to decode every film and call.
 */
#pragma once

namespace hub
{

/** Before Qt and the engine take out of the command line what is theirs. */
bool refusesGraphicsCard(int argc, const char* const* argv);

} // namespace hub
