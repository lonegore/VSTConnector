#include <juce_audio_processors/juce_audio_processors.h>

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
