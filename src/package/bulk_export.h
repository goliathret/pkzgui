#pragma once
#include "mod/mod_file.h"
#include "texture/texture.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <vector>

struct BulkExportOptions
{
    bool textures = true;
    bool sounds = true;
    bool models = true;
    bool files = true;
    ImageFormat textureFormat = ImageFormat::Png;
    bool modelsAsObj = false;
};

struct BulkExportCounts
{
    size_t textures = 0;
    size_t sounds = 0;
    size_t models = 0;
    size_t files = 0;
};

BulkExportCounts CountExportable(const PKPackage& package, const PKModPack* mod = nullptr);

class BulkExport
{
public:
    struct Result
    {
        size_t written = 0;
        std::vector<std::string> failures;
        bool cancelled = false;
    };

    ~BulkExport();

    size_t Start(const PKPackage& package, const PKModPack* mod, const std::filesystem::path& folder,
        const BulkExportOptions& options);
    bool IsRunning() const { return task.valid(); }
    void Cancel() { cancelled = true; }
    size_t Done() const { return done; }
    size_t Total() const { return total; }
    std::string Current() const;
    std::optional<Result> Poll();

private:
    struct Job
    {
        std::string name;
        std::filesystem::path path;
        std::function<void(const std::filesystem::path&)> write;
    };

    Result Run(const std::vector<Job>& jobs);

    std::future<Result> task;
    std::atomic<size_t> done{0};
    std::atomic<bool> cancelled{false};
    size_t total = 0;
    mutable std::mutex mutex;
    std::string current;
};
