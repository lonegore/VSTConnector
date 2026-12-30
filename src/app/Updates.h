#pragma once

#include <juce_core/juce_core.h>
#include <future>

namespace updates
{
struct Release
{
    juce::String version, digest;
    int bytes = 0;
    juce::String packageName() const;
    juce::String downloadUrl() const;
};

enum class Status { idle, checking, current, available, downloading, ready, checkFailed, downloadFailed, installFailed };

struct Result
{
    Status status;
    Release release {};
    juce::MemoryBlock executable {};
};

Result parseRelease (const juce::String& json, const juce::String& installed);
Result check (const juce::String& installed);
Result download (const Release&);
juce::MemoryBlock verifyPackage (const Release&, const juce::MemoryBlock&);

/** A check/download can outlive its settings sheet. Only the initiating sheet can apply it. */
class Worker
{
public:
    bool start (const Release& release);
    bool finished() const;
    Result take();

private:
    std::future<Result> job;
};

bool install (const Result&, const juce::File& program, const juce::File& testFolder = {});
void cleanPrevious (const juce::File& program);
void waitForPreviousInstance (const juce::StringArray& arguments);
}
