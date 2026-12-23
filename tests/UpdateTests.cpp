#include "TestSupport.h"
#include "app/Updates.h"

#include <windows.h>
#include <bcrypt.h>

namespace
{
class UpdateTests final : public juce::UnitTest
{
public:
    UpdateTests() : UnitTest ("Updates", "App") {}

    void runTest() override
    {
        using namespace updates;
        beginTest ("Stable versions compare numerically and only accept our release asset");
        const auto digest = juce::String::repeatedString ("a", 64);
        const auto json = juce::String (R"({"draft":false,"prerelease":false,"tag_name":"v0.1.10","assets":[)"
                                        R"({"name":"VST-Connector-0.1.10-x64.zip","size":12,"digest":"sha256:)") + digest
                        + R"(","browser_download_url":"https://github.com/lonegore/VSTConnector/releases/download/v0.1.10/VST-Connector-0.1.10-x64.zip"}]})";
        const auto result = parseRelease (json, "0.1.9");
        expect (result.status == Status::available && result.release.bytes == 12 && result.release.digest == digest);
        expect (parseRelease (json, "0.1.10").status == Status::current);
        expect (parseRelease (json, "0.1.10-beta.1").status == Status::available);
        expect (parseRelease (json, "0.2.0-beta.1").status == Status::current);
        expect (parseRelease (json, "0.2.0").status == Status::current);
        for (const auto& invalid : { json.replace ("false", "true"), json.replace ("github.com", "example.org"),
                                     json.replace ("0.1.10", "0.1.10-rc1"), json.replace ("0.1.10", "../10"), juce::String ("{}") })
            expect (parseRelease (invalid, "0.1.9").status == Status::checkFailed);
        for (const auto& manual : { json.replace (digest, "unknown"), json.replace ("12,", "999999999,") })
        {
            const auto response = parseRelease (manual, "0.1.9");
            expect (response.status == Status::available && response.release.bytes == 0);
        }

        beginTest ("Verify the archive before reading only the expected executable");
        juce::ZipFile::Builder zip;
        const juce::String content ("test file");
        zip.addEntry (std::make_unique<juce::MemoryInputStream> (content.toRawUTF8(), content.getNumBytesAsUTF8(), true), 6,
                      result.release.packageName() + "/VST Connector.exe", juce::Time::getCurrentTime());
        juce::MemoryOutputStream stream;
        expect (zip.writeToStream (stream, nullptr));
        auto bytes = stream.getMemoryBlock();
        BYTE hash[32] {};
        expect (BCryptHash (BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR> (bytes.getData()),
                            static_cast<ULONG> (bytes.getSize()), hash, sizeof (hash)) == 0);
        auto release = result.release;
        release.bytes = static_cast<int> (bytes.getSize());
        release.digest = juce::String::toHexString (hash, sizeof (hash), 0);
        const auto program = verifyPackage (release, bytes);
        expectEquals (program.toString(), content);
        auto wrong = release;
        wrong.version = "0.2.0";
        expect (verifyPackage (wrong, bytes).isEmpty());
        bytes[0] ^= 1;
        expect (verifyPackage (release, bytes).isEmpty());

        beginTest ("Invalid programs never replace the installed file");
        const test::TemporaryFolder folder;
        const auto target = folder.path.getChildFile ("VST Connector.exe");
        expect (target.replaceWithText ("installed"));
        expect (! install ({ Status::ready, release, program }, target, folder.path));
        expectEquals (target.loadFileAsString(), juce::String ("installed"));

        // Optional pre-release smoke test, outside offline CI.
        const auto version = juce::SystemStats::getEnvironmentVariable ("VSTC_TEST_RELEASE", {});
        if (version.isNotEmpty())
        {
            beginTest ("Check GitHub as an older client and verify the latest public release");
            const auto response = check ("0.0.0");
            expect (response.status == Status::available && response.release.version == version);
            expectEquals (response.release.digest, juce::SystemStats::getEnvironmentVariable ("VSTC_TEST_DIGEST", {}));
            expectEquals (response.release.bytes, juce::SystemStats::getEnvironmentVariable ("VSTC_TEST_BYTES", {}).getIntValue());
            const auto package = download (response.release);
            expect (package.status == Status::ready && ! package.executable.isEmpty());
        }
    }
};

UpdateTests updateTests;
}
