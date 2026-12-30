#include "model/model_picture.h"
#include "platform/platform.h"
#include "texture/texture.h"
#include "Resource/RZGeometry.h"
#include <stdexcept>

namespace
{
    RZModelPicture::View ViewOf(const PKPackage& package, const ModelPictureRequest& request)
    {
        switch (request.view)
        {
        case ModelPictureRequest::View::PhoneMenu:
            return RZModelPicture::PhoneMenu();
        case ModelPictureRequest::View::FlatBoard:
            return RZModelPicture::FlatBoard(package, request.model);
        default:
            return RZModelPicture::DefaultView(package, request.model);
        }
    }
}

ModelPictureRequest BeginModelPicture(const PackageSession& session)
{
    const auto resource = session.SelectedResource();
    if (!resource || resource->GetResourceType() != kCMResourceType_Geometry)
        throw std::runtime_error("Select a model first.");
    ModelPictureRequest request{*resource};

    const auto geometry = RZGeometry::Load(*session.package, *resource);
    for (uint32_t i = 0; i < geometry.materials.size(); ++i)
        if (!RZModelPicture::FindDonors(*session.package, *resource, i).empty())
            request.materials.emplace_back(i, geometry.materials[i].name);
    if (request.materials.empty())
        throw std::runtime_error("No picture material in this package fits " + resource->GetName() + ".");

    for (const auto& header : RZModelPicture::FindUnusedTextures(*session.package))
    {
        const auto texture = RZTexture::Load(*session.package, header);
        request.textures.emplace_back(header, header.GetName() + " (" + std::to_string(texture.desc.width) + " x " +
                                                  std::to_string(texture.desc.height) + ")");
    }
    if (request.textures.empty())
        throw std::runtime_error("Every texture in this package is in use, so there is nowhere to keep a picture.");
    return request;
}

void PutPictureOnModel(PackageSession& session, const ModelPictureRequest& request)
{
    if (!session.package || !request.IsComplete())
        throw std::runtime_error("Choose a picture and the texture that will hold it.");
    const CMChunkResourceHeader& texture = request.textures[size_t(request.texture)].first;
    RZModelPicture::Options options;
    options.fit = request.fit;
    options.focus = request.focus;
    options.material = request.materials.at(size_t(request.material)).first;
    options.view = ViewOf(*session.package, request);
    const auto picture = DecodeTextureImage(ReadFile(std::filesystem::u8path(request.picture)));
    RZModelPicture::Apply(*session.package, request.model, texture, picture, options);
    session.MarkEdited("", texture);
    session.MarkEdited("Picture put on " + request.model.GetName() + ". Save the package to write to disk.", request.model);
}
