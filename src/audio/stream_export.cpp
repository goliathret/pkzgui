#include "audio/stream_export.h"
#include "audio/audio.h"
#include "platform/platform.h"
#include <algorithm>

namespace
{
    // How much larger files get than the Wwise Vorbis of the game, measured on all streams
    constexpr double kWavRatio = 6.1;
    constexpr double kOggRatio = 1.3;

    std::filesystem::path StreamPath(const StreamLibrary& library, const StreamLibrary::Stream& stream)
    {
        const auto language = std::find_if(library.languages.begin(), library.languages.end(), [&](uint32_t choice) {
            return stream.languages == StreamLibrary::kShared ? choice == StreamLibrary::kShared
                                                              : (stream.languages & choice) != 0;
        });
        const auto folder = StreamLanguageName(language == library.languages.end() ? stream.languages : *language);
        return std::filesystem::u8path(folder) / std::filesystem::u8path(SanitizeFileName(stream.FileName()));
    }

    void ExportStream(const RZAudioStreams& file, const RZAudioStreams::Entry& entry, std::filesystem::path path, bool ogg)
    {
        const auto sample = RZAudioSample::FromStream(file, entry);
        if (ogg && sample.IsVorbis())
            WriteFile(path.concat(".ogg"), RZWwiseVorbis::BuildOgg(sample.data, *RZWwiseCodebooks::Find(file.File())));
        else
            ExportWav(sample, path.concat(".wav"));
    }

    std::string Cell(std::string text)
    {
        std::replace_if(text.begin(), text.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
        return text;
    }

    std::string SubtitleTable(const StreamLibrary& library, const std::vector<size_t>& selection,
        const std::map<uint32_t, std::string>& packages)
    {
        std::string table = "file\tpackages\tlanguage\tstart\tend\tspeaker\ttext\n";
        for (const size_t index : selection)
        {
            const auto& stream = library.streams[index];
            std::string names;
            for (const uint32_t id : stream.packages)
            {
                const auto name = packages.find(id);
                names += (names.empty() ? "" : ", ") + (name == packages.end() ? std::to_string(id) : name->second);
            }
            const std::string start = StreamPath(library, stream).generic_u8string() + '\t' + names + '\t';
            for (const auto& subtitle : stream.subtitles)
                table += start + StreamLanguageName(1u << subtitle.language) + '\t' + std::to_string(subtitle.start) + '\t' +
                    (subtitle.end < 0 ? "" : std::to_string(subtitle.end)) + '\t' + Cell(subtitle.speaker) + '\t' +
                    Cell(subtitle.text) + '\n';
        }
        return table;
    }
}

uint64_t EstimateStreamExport(const StreamLibrary& library, const std::vector<size_t>& selection, bool ogg)
{
    uint64_t size = 0;
    for (const size_t index : selection)
        size += library.streams[index].entry.waveSize;
    return uint64_t(double(size) * (ogg ? kOggRatio : kWavRatio));
}

std::vector<BulkExport::Job> StreamExportJobs(const StreamLibrary& library, const std::vector<size_t>& selection,
    const std::map<uint32_t, std::string>& packages, const std::filesystem::path& folder, const StreamExportOptions& options)
{
    std::vector<BulkExport::Job> jobs;
    jobs.reserve(selection.size() + 1);
    if (options.subtitles)
        jobs.push_back({"subtitles.tsv", folder / "subtitles.tsv",
            [&library, selection, packages](const std::filesystem::path& path) {
                const auto table = SubtitleTable(library, selection, packages);
                WriteFile(path, {table.begin(), table.end()});
            }});
    for (const size_t index : selection)
    {
        const auto& stream = library.streams[index];
        jobs.push_back({stream.FileName(), folder / StreamPath(library, stream),
            [&library, &stream, ogg = options.ogg](const std::filesystem::path& path) {
                ExportStream(library.file, stream.entry, path, ogg);
            }});
    }
    return jobs;
}
