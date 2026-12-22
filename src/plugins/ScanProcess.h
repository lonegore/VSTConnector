#pragma once

#include "plugins/PluginCatalog.h"

#include <functional>

/** Checks one module in a short-lived child process, so that a crashing or hanging plugin
    cannot take the program down. This is protection against accidents, not a security sandbox.
*/
namespace scanprocess
{

constexpr auto commandLineSwitch = "--scan-one";

/** Parent: runs "<executable> --scan-one <format> <path>". Blocks; use a background thread. */
ScannedModule check (const juce::File& executable, const PluginCandidate& candidate, int timeoutMs,
                     const std::function<bool()>& shouldCancel);

/** Child: the whole program in --scan-one mode. Returns the exit code. */
int runChild (const juce::StringArray& arguments);

} // namespace scanprocess
