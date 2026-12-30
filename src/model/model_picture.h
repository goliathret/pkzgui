#pragma once
#include "package/package_session.h"
#include "Resource/RZModelPicture.h"
#include <string>
#include <utility>
#include <vector>

struct ModelPictureRequest
{
    enum class View
    {
        Automatic,
        PhoneMenu,
        FlatBoard,
    };

    CMChunkResourceHeader model;
    std::vector<std::pair<uint32_t, std::string>> materials;
    std::vector<std::pair<CMChunkResourceHeader, std::string>> textures;
    std::string picture;
    int material = 0;
    int texture = -1;
    RZModelPicture::Fit fit = RZModelPicture::Fit::Fill;
    float focus = 0.5f;
    View view = View::Automatic;

    bool IsComplete() const { return !picture.empty() && texture >= 0 && size_t(texture) < textures.size(); }
};

ModelPictureRequest BeginModelPicture(const PackageSession& session);
void PutPictureOnModel(PackageSession& session, const ModelPictureRequest& request);
