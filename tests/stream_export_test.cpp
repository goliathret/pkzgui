#include "audio/stream_export.h"
#include "platform/platform.h"
#include "tests/stream_file_fixture.h"
#include "check.h"
#include <iostream>
#include <thread>

namespace
{
    BulkExport::Result Finish(BulkExport& bulk)
    {
        for (;;)
        {
            if (auto result = bulk.Poll())
                return *result;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void WorkerTests(const std::filesystem::path& folder)
    {
        std::vector<BulkExport::Job> jobs;
        for (int i = 0; i < 200; ++i)
            jobs.push_back({std::to_string(i), folder / std::to_string(i % 3) / std::to_string(i),
                [i](const std::filesystem::path& path) {
                    if (i % 50 == 0)
                        throw std::runtime_error("broken");
                    WriteFile(path, {uint8_t(i)});
                }});
        BulkExport bulk;
        bulk.Start(jobs, 4);
        const auto result = Finish(bulk);
        Check(result.written == 196 && result.failures.size() == 4 && !result.cancelled && bulk.Done() == 200,
            "Workers lost or repeated files");
        Check(ReadFile(folder / "1" / "7") == std::vector<uint8_t>{7}, "Workers mixed up files");
    }

    void StreamTests(const std::filesystem::path& folder)
    {
        const auto path = folder / RZAudioStreams::kFileName;
        WriteFile(path, StreamFileFixture::Build(true));
        const auto library = StreamLibrary::Load(path);
        StreamExportOptions options;
        const auto jobs = StreamExportJobs(library, {0}, {{77, "Bank_Main"}}, folder / "out", options);
        Check(jobs.size() == 2 && jobs[1].path == folder / "out" / "French" / "ANN_0x1234", "Stream files have the wrong place");
        BulkExport bulk;
        bulk.Start(jobs, 2);
        const auto result = Finish(bulk);
        Check(result.written == 1 && result.failures.size() == 1, "A broken stream stopped the others");
        const auto bytes = ReadFile(folder / "out" / "subtitles.tsv");
        const std::string table(bytes.begin(), bytes.end());
        Check(table.find("French/ANN_0x1234\tBank_Main\tEnglish\t1.500000\t\tANN\tB\n") != std::string::npos,
            "Subtitle table differs");
        options.subtitles = false;
        Check(StreamExportJobs(library, {0}, {}, folder, options).size() == 1, "Unwanted subtitles were written");
        Check(EstimateStreamExport(library, {0}, false) > EstimateStreamExport(library, {0}, true), "Size estimate differs");
    }
}

int main()
{
    try
    {
        const TemporaryDirectory files;
        WorkerTests(files.Path() / "workers");
        StreamTests(files.Path());
        std::cout << "Stream extraction, subtitles and workers passed\n";
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
