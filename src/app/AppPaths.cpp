#include "app/AppPaths.h"

AppPaths AppPaths::forCurrentUser()
{
    return { juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VST Connector") };
}
