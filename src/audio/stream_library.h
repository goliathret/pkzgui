#pragma once
#include "Resource/RZAudioStreams.h"
#include <map>
#include <string>
#include <vector>

struct StreamLibrary
{
    static constexpr uint32_t kShared = UINT32_MAX;

    struct Stream
    {
        RZAudioStreams::Entry entry;
        uint32_t languages = 0;
        std::vector<uint32_t> packages;
        std::vector<RZAudioStreams::Subtitle> subtitles;

        std::string Label(uint32_t language) const;
        std::string FileName() const;
    };

    RZAudioStreams file;
    std::vector<Stream> streams;
    std::vector<uint32_t> languages;

    static StreamLibrary Load(const std::filesystem::path& path);
    std::vector<size_t> Filter(const std::string& query, uint32_t language,
        const std::map<uint32_t, std::string>& packages) const;
};

std::string StreamLanguageName(uint32_t language);
