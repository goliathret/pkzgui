#include "audio/stream_library.h"
#include "platform/platform.h"
#include "ui/widgets.h"
#include <algorithm>
#include <sstream>
#include <unordered_map>

namespace
{
    size_t SubtitleLanguage(uint32_t language)
    {
        size_t index = 0;
        while (language > 1 && language != StreamLibrary::kShared)
        {
            language >>= 1;
            ++index;
        }
        return index;
    }
}

std::string StreamLanguageName(uint32_t language)
{
    switch (language)
    {
    case 1: return "English";
    case 2: return "French";
    case 4: return "Spanish";
    case 8: return "Italian";
    case 16: return "German";
    case 32: return "Russian";
    case StreamLibrary::kShared: return "Shared";
    }
    return HexString(language);
}

std::string StreamLibrary::Stream::Label(uint32_t language) const
{
    std::string label;
    for (const auto& subtitle : subtitles)
        if (subtitle.language == SubtitleLanguage(language))
            label += (!label.empty() ? " " : subtitle.speaker.empty() ? "" : subtitle.speaker + ": ") + subtitle.text;
    return label.empty() ? HexString(entry.crc) : label;
}

std::string StreamLibrary::Stream::FileName() const
{
    const std::string crc = HexString(entry.crc);
    return subtitles.empty() || subtitles.front().speaker.empty() ? crc : subtitles.front().speaker + "_" + crc;
}

StreamLibrary StreamLibrary::Load(const std::filesystem::path& path)
{
    StreamLibrary library;
    library.file = RZAudioStreams::Open(path);
    std::unordered_map<uint64_t, size_t> known;
    for (const auto& entry : library.file.Entries())
    {
        const auto [place, added] = known.emplace(entry.offset, library.streams.size());
        if (added)
        {
            library.streams.push_back({entry});
            library.streams.back().subtitles = library.file.ReadSubtitles(entry);
        }
        auto& stream = library.streams[place->second];
        stream.languages |= entry.languageMask;
        if (std::find(stream.packages.begin(), stream.packages.end(), entry.packageId) == stream.packages.end())
            stream.packages.push_back(entry.packageId);
        if (std::find(library.languages.begin(), library.languages.end(), entry.languageMask) == library.languages.end())
            library.languages.push_back(entry.languageMask);
    }
    return library;
}

std::vector<size_t> StreamLibrary::Filter(const std::string& query, uint32_t language,
    const std::map<uint32_t, std::string>& names) const
{
    std::vector<std::string> words;
    std::istringstream input(query);
    for (std::string word; input >> word;)
        words.push_back(word);
    std::vector<size_t> matches;
    for (size_t i = 0; i < streams.size(); ++i)
    {
        const Stream& stream = streams[i];
        const bool isShared = stream.languages == kShared;
        if (language == kShared ? !isShared : isShared || !(stream.languages & language))
            continue;
        std::string text = words.empty() ? "" : stream.Label(language) + ' ' + HexString(stream.entry.crc);
        for (const uint32_t id : stream.packages)
            if (const auto name = names.find(id); !words.empty() && name != names.end())
                text += ' ' + name->second;
        if (std::all_of(words.begin(), words.end(), [&](const auto& word) { return ContainsIgnoreCase(text, word); }))
            matches.push_back(i);
    }
    return matches;
}
