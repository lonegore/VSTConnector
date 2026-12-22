#include <juce_audio_processors/juce_audio_processors.h>
#include "app/Updates.h"

#include <cstdlib>
#include <iostream>

namespace
{

class ConsoleRunner final : public juce::UnitTestRunner
{
    void logMessage (const juce::String& message) override { std::cout << message << std::endl; }
};

} // namespace

/** Usage: vstc_tests [category]. Without arguments every category runs. */
int main (int argc, char* argv[])
{
    // ProcessTests runs a disposable copy of this binary as the old, still-running image.
    if (argc == 2 && juce::String (argv[1]) == "--test-self-update")
    {
        const auto self = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        updates::Result update { updates::Status::ready, { VSTC_VERSION, {} } };
        return self.getFileName() == "update-stub.exe" && juce::File (TEST_APP_PATH).loadFileAsData (update.executable)
            && updates::install (update, self, self.getParentDirectory()) ? 0 : 1;
    }

    juce::SystemStats::setApplicationCrashHandler ([] (void*)
    {
        std::cout << "CRASHED\n" << juce::SystemStats::getStackBacktrace() << std::endl;
        std::_Exit (3);
    });

    const juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ConsoleRunner runner;
    runner.setAssertOnFailure (false);

    if (argc > 1)
        runner.runTestsInCategory (argv[1]);
    else
        runner.runAllTests();

    auto failures = 0;

    for (int i = 0; i < runner.getNumResults(); ++i)
        failures += runner.getResult (i)->failures;

    if (runner.getNumResults() == 0)
    {
        std::cout << "No tests were found." << std::endl;
        return 2;
    }

    std::cout << (failures == 0 ? "PASSED" : "FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
