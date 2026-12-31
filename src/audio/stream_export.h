#pragma once
#include "audio/stream_library.h"
#include "package/bulk_export.h"

struct StreamExportOptions
{
    bool listedOnly = false;
    bool ogg = false;
    bool subtitles = true;
};

uint64_t EstimateStreamExport(const StreamLibrary& library, const std::vector<size_t>& selection, bool ogg);
std::vector<BulkExport::Job> StreamExportJobs(const StreamLibrary& library, const std::vector<size_t>& selection,
    const std::map<uint32_t, std::string>& packages, const std::filesystem::path& folder, const StreamExportOptions& options);
