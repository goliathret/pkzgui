#pragma once
#include "app/app_menu.h"
#include "mod/mod_file.h"
#include "package/package_session.h"
#include <string>

class ModPreview
{
public:
    ModPreview() = default;
    ~ModPreview();
    ModPreview(const ModPreview&) = delete;
    ModPreview& operator=(const ModPreview&) = delete;

    void Update(const PackageSession& session);
    void Clear();
    Command Draw() const;
    void DrawFields() const;

    bool IsActive() const { return active; }

private:
    void Show(const PackageSession& session);

    SelectionKey shown;
    bool active = false;
    std::string title;
    std::string error;
    const PKModPack::File* file = nullptr;
    ModFileContents contents;
    unsigned int texture = 0;
};
