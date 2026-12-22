#pragma once

/** What the setup writes and the APO reads. */
namespace apo::registry
{

/** Has one subkey for each enabled endpoint, named after its ID. */
inline constexpr auto ownKey = L"SOFTWARE\\VST Connector Capture";
inline constexpr auto user = L"User"; // the SID that may connect
inline constexpr auto added = L"Added"; // for the setup itself: the values it has put into the settings of the device
inline constexpr auto created = L"Created"; // for the setup: the device had no settings for effects at all

} // namespace apo::registry
