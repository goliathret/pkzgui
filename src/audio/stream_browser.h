#pragma once
#include "audio/audio.h"
#include "audio/stream_library.h"
#include <future>
#include <optional>

class StreamBrowser
{
public:
    void Open(const std::filesystem::path& path, std::map<uint32_t, std::string> packages);
    void Close() { active = false; }
    void Poll(std::string& status, std::string& error);
    bool IsActive() const { return active; }
    bool IsLoading() const { return pending.valid(); }

    void DrawList(float height);
    void DrawTitle() const;
    void DrawFields() const;
    void DrawSubtitles() const;
    std::optional<RZAudioSample> TakeSample();
    const StreamLibrary* Library() const { return library ? &*library : nullptr; }
    const std::vector<size_t>& Listed() const { return matches; }
    const std::map<uint32_t, std::string>& Packages() const { return packages; }
    bool HasSelection() const { return selected.has_value(); }

private:
    void Refresh();

    std::filesystem::path path;
    std::map<uint32_t, std::string> packages;
    std::future<StreamLibrary> pending;
    std::optional<StreamLibrary> library;
    std::vector<size_t> matches;
    std::optional<size_t> selected;
    bool picked = false;
    bool active = false;
    uint32_t language = 1;
    char filter[128] = {};
};
