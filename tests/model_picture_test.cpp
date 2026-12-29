#include "model/model_picture.h"
#include "model/model_preview.h"
#include "platform/platform.h"
#include "BaseUtils/BUPng.h"
#include "tests/model_picture_fixture.h"
#include <cstdio>
#include <iostream>

namespace
{
    void Check(bool ok, const char* message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }

    template<typename Function>
    bool Throws(Function&& function)
    {
        try
        {
            function();
        }
        catch (const std::exception&)
        {
            return true;
        }
        return false;
    }

    const CMChunk* Resource(const PackageSession& session, const std::string& name)
    {
        return session.package->FindChunkIf([&](const CMChunk& chunk) {
            const auto* header = chunk.GetMaskedID() == GenSub_Resource ? chunk.FindChild(GenSub_ResourceHeader) : nullptr;
            return header && CMChunkResourceHeader(*header).GetName() == name;
        });
    }
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2, "Expected fixture directory");
        const auto dir = std::filesystem::u8path(argv[1]);
        std::filesystem::create_directories(dir);
        const auto path = dir / "backdrop.pak";
        WriteFile(path, ModelPictureFixture::Fixture().Serialize());
        const auto picture = ModelPictureFixture::Quarters(200, 400);
        WriteFile(dir / "picture.png", BUPng::EncodeRGBA8(picture.rgba.data(), picture.width, picture.height));

        PackageSession session;
        Check(session.Load(path.u8string()), "Fixture did not load");
        Check(Throws([&] { BeginModelPicture(session); }), "A request started without a model");
        session.selected = Resource(session, "Spare");
        Check(Throws([&] { BeginModelPicture(session); }), "A texture was taken for a model");
        session.selected = Resource(session, "Backdrop")->FindChild(Geo_Geometry)->FindChild(Geo_TextureCRC);
        ModelPreview preview;
        preview.Update(session);
        Check(preview.Error().empty() && !preview.PackageTexture(0), "The backdrop should start without a picture");
        const auto untouched = session.package->Serialize();
        Check(Throws([&] { preview.ApplyMaterialFlags(session, 0, 0x80000); }) && !session.dirty &&
                session.package->Serialize() == untouched,
            "Edge of Time's flags were written into another game's material");

        auto request = BeginModelPicture(session);
        Check(request.materials.size() == 1 && request.textures.size() == 1 && !request.IsComplete(),
            "The dialog offered the wrong materials or textures, or chose one by itself");
        Check(Throws([&] { PutPictureOnModel(session, request); }), "An incomplete request was accepted");
        request.texture = 0;
        request.picture = (dir / "missing.png").u8string();
        Check(Throws([&] { PutPictureOnModel(session, request); }) && !session.dirty &&
                session.package->Serialize() == untouched,
            "A missing picture changed the package");

        request.picture = (dir / "picture.png").u8string();
        request.fit = RZModelPicture::Fit::Whole;
        const auto* selected = session.selected;
        PutPictureOnModel(session, request);
        Check(session.dirty && session.selected == selected && session.SelectedResource() &&
                session.SelectedResource()->GetName() == "Backdrop",
            "The edit lost the selection");
        preview.Update(session);
        Check(preview.Error().empty() && preview.PackageTexture(0) && preview.PackageTexture(0)->GetName() == "Spare" &&
                preview.TriangleCount() == 6,
            "The preview does not show the picture");
        Check(session.Save(path.u8string()) && !session.dirty, "Save failed");
        PackageSession reloaded;
        Check(reloaded.Load(path.u8string()), "Saved package did not reload");
        reloaded.selected = Resource(reloaded, "Backdrop");
        preview.Update(reloaded);
        Check(preview.Error().empty() && preview.TriangleCount() == 6 && preview.PackageTexture(0), "The picture was not saved");
        std::cout << "Model picture request, edit, selection, preview and save tests passed\n";
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
