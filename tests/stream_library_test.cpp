#include "audio/stream_library.h"
#include "platform/platform.h"
#include "tests/stream_file_fixture.h"
#include "check.h"
#include <iostream>

int main()
{
    try
    {
        const TemporaryDirectory files;
        const auto path = files.Path() / RZAudioStreams::kFileName;
        const std::map<uint32_t, std::string> packages{{77, "Bank_Main"}};
        for (const bool little : {true, false})
        {
            WriteFile(path, StreamFileFixture::Build(little));
            const auto library = StreamLibrary::Load(path);
            Check(library.streams.size() == 1 && library.languages == std::vector<uint32_t>{2}, "Streams were not collected");
            const auto& stream = library.streams.front();
            Check(stream.Label(1) == "ANN: \xC3\xA9 B" && stream.Label(2) == "0x1234", "Stream labels differ");
            Check(stream.FileName() == "ANN_0x1234", "Stream file name differs");
            Check(library.Filter("", 2, packages).size() == 1 && library.Filter("", 1, packages).empty() &&
                    library.Filter("", StreamLibrary::kShared, packages).empty(), "Language filter differs");
            Check(library.Filter("bank", 2, packages).size() == 1 && library.Filter("1234", 2, packages).size() == 1 &&
                    library.Filter("bank 1234", 2, packages).size() == 1 &&
                    library.Filter("bank tower", 2, packages).empty(), "Search differs");
        }
        Check(StreamLanguageName(4) == "Spanish" && StreamLanguageName(StreamLibrary::kShared) == "Shared", "Language names differ");
        std::cout << "Stream labels, languages and search passed\n";
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
