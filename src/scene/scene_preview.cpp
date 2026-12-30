#include "scene/scene_preview.h"
#include "Resource/RZTexture.h"
#include "Resource/ResourceLookup.h"
#include "ui/widgets.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
BUVector3 Position(const BUMatrix& transform)
{
    return {transform.m[3][0], transform.m[3][1], transform.m[3][2]};
}

void AimCamera(OrbitCamera& camera, const BUVector3& eye, const BUVector3& direction, const BUVector3& vertical)
{
    BUVector3 forward = direction;
    forward.Normalize();
    BUVector3 right = forward.Cross(vertical);
    right.Normalize();
    BUMatrix basis(right, right.Cross(forward), -forward);
    basis.ToQuat(camera.rotation);
    camera.distance = 10;
    camera.target = eye + forward * camera.distance;
}

const CMChunk* SelectedBody(const CMChunk& chunk, uint32_t type)
{
    return chunk.GetMaskedID() == type ? &chunk : chunk.FindChild(type);
}
}

ScenePreview::~ScenePreview()
{
    Clear();
}

void ScenePreview::Clear()
{
    for (auto& entry : textures)
        renderer.DeleteTexture(entry.second);
    textures.clear();
    renderer.Release();
    actors.clear();
    meshes.clear();
    styles.clear();
    joints.clear();
    parents.clear();
    missing.clear();
    scene.reset();
    cameraTrack.reset();
    particle.reset();
    trail.reset();
    header.reset();
    title.clear();
    error.clear();
    textureName.clear();
    active = playing = soundFollows = false;
    frameOnDraw = dirty = true;
    trailLayer = 0;
    time = 0;
}

void ScenePreview::Update(const PackageSession& session, const std::optional<CMChunkResourceHeader>& owner,
                          std::vector<const PKPackage*> packages)
{
    const auto key = SelectionKey::Of(session);
    if (key == shown)
    {
        if (UsesDependencies() && packages != dependencies)
        {
            dependencies = std::move(packages);
            RebuildAssets();
        }
        return;
    }
    Clear();
    dependencies = std::move(packages);
    shown = key;
    if (!key.package || !key.chunk)
        return;

    const CMChunk& chunk = *key.chunk;
    header = owner;
    title = owner ? owner->GetName() : ToString(chunk.GetIDToEnum());
    try
    {
        if (chunk.GetMaskedID() == GenSub_Resource && chunk.HasWideLength() && !chunk.isLittleEndian && chunk.FindChild(CutScene))
        {
            active = true;
            scene = RZCutscene::Load(*key.package, chunk, dependencies);
            LoadActors();
        }
        else if (const auto* body = SelectedBody(chunk, Particle_Resource); body && RZParticle::Matches(*body))
        {
            active = true;
            particle = RZParticle::Load(*body);
            Texture(particle->textureCRC);
        }
        else if (const auto* body = SelectedBody(chunk, MotionTrail); body && RZMotionTrail::Matches(*body))
        {
            active = true;
            trail = RZMotionTrail::Load(*body);
            time = std::max(0.f, trail->lifetime);
            Texture(trail->textureCRC);
        }
        else
        {
            const CMChunk* binary = SelectedBody(chunk, BinaryData_Data);
            if (!binary && chunk.GetMaskedID() == GenSub_Resource && owner &&
                owner->GetResourceType() == kCMResourceType_BinaryData)
                if (const auto* post = key.package->FindRootAtOffset(owner->GetDataOffset()))
                    binary = post->FindChild(BinaryData_Data);
            if (binary && RZCameraTrack::Matches(*binary))
            {
                active = true;
                cameraTrack = RZCameraTrack::Load(*binary);
            }
        }
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
    }
}

void ScenePreview::RebuildAssets()
{
    for (auto& entry : textures)
        renderer.DeleteTexture(entry.second);
    textures.clear();
    renderer.Release();
    actors.clear();
    meshes.clear();
    styles.clear();
    missing.clear();
    textureName.clear();
    frameOnDraw = dirty = true;
    try
    {
        if (scene)
        {
            scene = RZCutscene::Load(*shown.package, *shown.chunk, dependencies);
            LoadActors();
        }
        if (particle || trail)
            Texture(particle ? particle->textureCRC : trail->textureCRC);
        error.clear();
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
    }
}

std::optional<ScenePreview::Resource> ScenePreview::FindResource(uint32_t type, uint32_t crc) const
{
    const ResourceReference reference{type, crc};
    const auto matches = ResolveResources(*shown.package, dependencies, {reference}, header ? &*header : nullptr);
    if (const auto match = matches.find(reference.Key()); match != matches.end() && match->second)
        return Resource{match->second.package, match->second.chunk, CMChunkResourceHeader(*match->second.header)};
    return {};
}

const ModelRenderer::Texture& ScenePreview::Texture(uint32_t crc)
{
    auto [entry, added] = textures.try_emplace(crc);
    if (!added)
        return entry->second;
    const auto reference = FindResource(kCMResourceType_Texture, crc);
    if (!reference)
    {
        if (scene && crc)
            AddMissingResource(kCMResourceType_Texture, crc, "texture");
        return entry->second;
    }
    const auto decoded = RZTexture::Load(*reference->package, reference->header);
    const auto width = decoded.desc.width, height = decoded.desc.height;
    if (width > ModelRenderer::kMaxTextureSize || height > ModelRenderer::kMaxTextureSize)
        throw std::runtime_error("Effect or actor texture exceeds the preview size limit.");
    entry->second = renderer.UploadTexture(decoded.DecodeLevel0(), width, height, particle || trail);
    if (particle || trail)
        textureName = reference->header.GetName();
    return entry->second;
}

void ScenePreview::AddMissingResource(uint32_t type, uint32_t crc, const char* label)
{
    const MissingResource need{type, crc, label};
    if (std::find(missing.begin(), missing.end(), need) == missing.end())
        missing.push_back(need);
}

void ScenePreview::LoadActors()
{
    for (const auto& binding : scene->actors)
    {
        auto& actor = actors.emplace_back();
        actor.name = binding.animation ? binding.animation->name : HexString(binding.animationCRC);
        actor.meshStart = meshes.size();
        if (!binding.animation)
        {
            actor.warning = "Missing animation";
            AddMissingResource(kCMResourceType_HAnim, binding.animationCRC, "animation");
            continue;
        }
        const uint32_t rigCRC = binding.animation->info.hierarchyCRC;
        const auto rig = FindResource(kCMResourceType_Hierarchy, rigCRC);
        if (!rig)
        {
            actor.warning = "Missing rig " + HexString(rigCRC);
            AddMissingResource(kCMResourceType_Hierarchy, rigCRC, "rig");
            continue;
        }
        try
        {
            actor.rig = RZHierarchy::Load(*rig->chunk, rig->package->isLittleEndian);
            for (size_t i = 0; i < actor.rig->bones.size(); ++i)
                if (actor.rig->bones[i].name == "Joint_GoliathCam")
                    actor.cameraBone = int(i);
            if (actor.cameraBone >= 0)
                continue;
            const auto geometry = FindResource(kCMResourceType_Geometry, rigCRC);
            if (!geometry)
            {
                actor.warning = "Missing geometry " + HexString(rigCRC);
                AddMissingResource(kCMResourceType_Geometry, rigCRC, "mesh");
                continue;
            }
            actor.bind = RZGeometry::Load(*geometry->package, geometry->header);
            try
            {
                actor.skin = RZGeometrySkin::Load(*geometry->package, geometry->header, actor.bind,
                                                 !binding.animation->morphTracks.empty());
                actor.skin->Validate(*actor.rig);
            }
            catch (const std::exception& ex)
            {
                actor.skin.reset();
                actor.warning = ex.what();
                continue;
            }
            actor.pose = actor.bind;
            meshes.insert(meshes.end(), actor.bind.meshes.begin(), actor.bind.meshes.end());
            for (const auto& mesh : actor.bind.meshes)
            {
                auto& style = styles.emplace_back();
                style.uvDivisor = mesh.integerUV ? 1024.f : 1.f;
                if (mesh.material >= actor.bind.materials.size())
                    continue;
                const auto& material = actor.bind.materials[mesh.material];
                std::copy_n(material.color, 3, style.color);
                try
                {
                    if (mesh.hasUV)
                        style.texture = Texture(material.textureCRC).id;
                }
                catch (const std::exception& ex)
                {
                    actor.warning = ex.what();
                }
            }
        }
        catch (const std::exception& ex)
        {
            actor.warning = ex.what();
            actor.rig.reset();
        }
    }
}

void ScenePreview::SampleActors(OrbitCamera& view)
{
    joints.clear();
    parents.clear();
    for (size_t index = 0; index < actors.size(); ++index)
    {
        auto& actor = actors[index];
        if (!actor.rig)
            continue;
        const auto& binding = scene->actors[index];
        const auto& animation = *binding.animation;
        const auto world = actor.rig->WorldPose(animation.Sample(*actor.rig, time));
        if (actor.cameraBone >= 0 && followCamera)
        {
            const auto& source = world[size_t(actor.cameraBone)];
            AimCamera(view, Position(source), {source.m[2][0], source.m[2][1], source.m[2][2]},
                      {source.m[1][0], source.m[1][1], source.m[1][2]});
            continue;
        }
        if (showSkeleton || !actor.skin)
        {
            const uint32_t first = uint32_t(joints.size());
            for (size_t i = 0; i < world.size(); ++i)
            {
                const uint32_t parent = actor.rig->bones[i].parent;
                joints.push_back(Position(world[i]));
                parents.push_back(parent == UINT32_MAX ? parent : parent + first);
            }
        }
        if (!actor.skin)
            continue;
        actor.skin->Apply(*actor.rig, world, actor.bind, actor.pose, animation.SampleMorphs(time));
        for (size_t i = 0; i < actor.pose.meshes.size(); ++i)
        {
            auto& mesh = meshes[actor.meshStart + i];
            mesh.positions.swap(actor.pose.meshes[i].positions);
            mesh.normals.swap(actor.pose.meshes[i].normals);
        }
    }
    renderer.UpdateVertices(meshes);
}

void ScenePreview::DrawViewport(bool path)
{
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 16 || size.y < 16)
        return;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##scene viewport", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const auto& io = ImGui::GetIO();
    const BUVector2 mouse(io.MousePos.x - origin.x, io.MousePos.y - origin.y), viewport(size.x, size.y);
    if (ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        orbit.BeginOrbit(mouse, viewport);
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
    {
        orbit.Orbit(mouse, viewport);
        dirty = true;
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle))
    {
        orbit.Pan({io.MouseDelta.x, io.MouseDelta.y}, viewport);
        dirty = true;
    }
    if (ImGui::IsItemHovered() && io.MouseWheel)
    {
        orbit.Zoom(io.MouseWheel, mouse, viewport);
        dirty = true;
    }
    const float pixelWidth = size.x * io.DisplayFramebufferScale.x;
    const float pixelHeight = size.y * io.DisplayFramebufferScale.y;
    const float scale = std::min({1.f, 1920.f / pixelWidth, 1200.f / pixelHeight});
    const int width = std::max(1, int(pixelWidth * scale)), height = std::max(1, int(pixelHeight * scale));
    if (dirty || !renderer.HasFrame(width, height))
    {
        OrbitCamera view = orbit;
        if (!path)
            SampleActors(view);
        if (frameOnDraw)
        {
            BUAABB bounds;
            const float limit = std::numeric_limits<float>::max();
            bounds.mMin.Set(limit);
            bounds.mMax.Set(-limit);
            const auto include = [&](const BUVector3& point) { bounds.mMin.Min(point); bounds.mMax.Max(point); };
            for (const auto& point : joints)
                include(point);
            for (const auto& mesh : meshes)
                for (size_t i = 0; i < mesh.positions.size(); i += 3)
                    include({mesh.positions[i], mesh.positions[i + 1], mesh.positions[i + 2]});
            orbit.Frame(bounds, size.x / size.y);
            frameOnDraw = false;
            if (path || !followCamera || std::none_of(actors.begin(), actors.end(), [](const auto& a) { return a.cameraBone >= 0; }))
                view = orbit;
        }
        if (path)
        {
            const int frame = int(std::min(cameraTrack->transforms.size() - 1, size_t(time * cameraTrack->framesPerSecond)));
            joints.push_back(cameraTrack->points[size_t(frame)]);
            parents.push_back(uint32_t(frame));
            renderer.RenderSkeleton(joints, parents, view, width, height, frame);
            joints.pop_back();
            parents.pop_back();
        }
        else
        {
            const ModelRenderer::BoneOverlay skeleton{&joints, &parents};
            renderer.Render(meshes, styles, view, true, width, height, joints.empty() ? nullptr : &skeleton);
        }
        dirty = false;
    }
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(renderer.FrameTexture()), origin,
        {origin.x + size.x, origin.y + size.y}, {0, 1}, {1, 0});
}

void ScenePreview::DrawScene()
{
    const bool hasCamera = std::any_of(actors.begin(), actors.end(), [](const auto& actor) { return actor.cameraBone >= 0; });
    if (hasCamera)
    {
        dirty |= ImGui::Checkbox("Scene camera", &followCamera);
        ImGui::SameLine();
    }
    dirty |= ImGui::Checkbox("Skeletons", &showSkeleton);
    ImGui::SameLine();
    if (ImGui::Button("Frame actors"))
    {
        followCamera = false;
        frameOnDraw = dirty = true;
    }
    if (std::any_of(actors.begin(), actors.end(), [](const auto& actor) { return !actor.rig; }))
        ImGui::TextDisabled("Add dependency packages to resolve missing rigs. See the inspector for their IDs.");
    DrawViewport(false);
}

void ScenePreview::DrawCamera()
{
    if (joints.empty())
        for (const auto& transform : cameraTrack->transforms)
        {
            parents.push_back(parents.empty() ? UINT32_MAX : uint32_t(parents.size() - 1));
            joints.push_back(Position(transform));
        }
    const size_t frame = std::min(cameraTrack->transforms.size() - 1, size_t(time * cameraTrack->framesPerSecond));
    const auto eye = joints[frame];
    ImGui::Text("Frame %zu / %zu   %.2f, %.2f, %.2f", frame + 1, joints.size(), eye.x, eye.y, eye.z);
    DrawViewport(true);
}

std::optional<RZAudioSample> ScenePreview::AudioSample() const
{
    if (!scene || scene->audio.empty())
        return {};
    auto sample = RZAudioSample::FromChunk(*shown.package, *scene->audio.front().sample);
    sample.name = scene->name;
    return sample;
}

bool ScenePreview::DrawTimeline(float duration)
{
    ImGui::SetNextItemWidth(-1);
    const bool changed = ImGui::SliderFloat("##preview time", &time, 0, duration, "%.3f s");
    dirty |= changed;
    return changed;
}

void ScenePreview::PlayScene(AudioPlayer& player, const std::optional<RZAudioSample>& audio)
{
    if (!scene || !error.empty())
        return;
    playing = !playing;
    if (!playing)
    {
        if (soundFollows)
            player.Pause();
        return;
    }
    if (time >= scene->duration)
        time = 0;
    soundFollows = audio.has_value();
    if (soundFollows && time >= scene->audio.front().start)
    {
        const float position = time - scene->audio.front().start;
        if (!player.IsLoaded())
            player.LoadAndPlay(*audio, position);
        else if (position < player.Duration())
        {
            player.Seek(position);
            player.Play();
        }
    }
    dirty = true;
}

void ScenePreview::UpdateSceneTime(AudioPlayer& player, const std::optional<RZAudioSample>& audio)
{
    if (!playing || (soundFollows && player.IsBusy()))
        return;
    if (soundFollows && player.IsPlaying())
        time = player.Position() + scene->audio.front().start;
    else
    {
        const float before = time;
        time += ImGui::GetIO().DeltaTime;
        if (soundFollows && audio && before < scene->audio.front().start && time >= scene->audio.front().start)
        {
            if (player.IsLoaded())
            {
                player.Seek(time - scene->audio.front().start);
                player.Play();
            }
            else
                player.LoadAndPlay(*audio, time - scene->audio.front().start);
        }
    }
    if (time >= scene->duration)
    {
        time = scene->duration;
        playing = false;
        if (soundFollows)
            player.Pause();
    }
    dirty = true;
}

Command ScenePreview::Draw(AudioPlayer& player, const std::optional<RZAudioSample>& audio)
{
    ImGui::PushID(shown.chunk);
    SelectableText("##Scene name", title);
    Command command = Command::None;
    try
    {
        if (error.empty() && scene)
        {
            UpdateSceneTime(player, audio);
            if (ImGui::Button(playing ? "Pause scene" : "Play scene"))
                command = Command::PlayCutscene;
            if (audio)
            {
                ImGui::SameLine();
                if (ImGui::Button("Extract WAV..."))
                    command = Command::ExtractAudio;
            }
            if (DrawTimeline(scene->duration) && soundFollows && player.IsLoaded())
            {
                const float position = time - scene->audio.front().start;
                if (position < 0 || position >= player.Duration())
                    player.Pause();
                else
                {
                    player.Seek(position);
                    if (playing)
                        player.Play();
                }
            }
            DrawScene();
        }
        else if (error.empty() && cameraTrack)
        {
            if (ImGui::Button(playing ? "Pause path" : "Play path"))
                playing = !playing;
            if (playing)
            {
                time = std::fmod(time + ImGui::GetIO().DeltaTime, std::max(.001f, cameraTrack->Duration()));
                dirty = true;
            }
            DrawTimeline(cameraTrack->Duration());
            DrawCamera();
        }
        else if (error.empty())
            DrawEffect();
    }
    catch (const std::exception& ex)
    {
        player.Pause();
        playing = false;
        error = ex.what();
    }
    if (!error.empty())
        SelectableText("##Scene error", error);
    ImGui::PopID();
    return command;
}

void ScenePreview::DrawFields() const
{
    if (!error.empty())
        FieldRow("error", error);
    if (scene)
    {
        FieldRow("duration", std::to_string(scene->duration) + " s");
        FieldRow("actors", std::to_string(scene->actors.size()));
        for (size_t i = 0; i < actors.size(); ++i)
        {
            const auto& actor = actors[i];
            FieldRow(("actor " + std::to_string(i + 1)).c_str(), actor.name);
            if (!actor.warning.empty())
                FieldRow("asset status", actor.warning);
        }
        for (const auto& entry : scene->streams)
            FieldRow(("stream " + HexString(entry.offset)).c_str(), std::to_string(entry.start) + " to " + std::to_string(entry.end) + " s");
        for (const auto& event : scene->events)
            FieldRow(("event " + HexString(event.type)).c_str(), std::to_string(event.time) + " s  " + HexString(event.arguments[0]));
        FieldRow("audio tracks", std::to_string(scene->audio.size()));
    }
    if (cameraTrack)
    {
        FieldRow("frames", std::to_string(cameraTrack->transforms.size()));
        FieldRow("frame rate", std::to_string(cameraTrack->framesPerSecond) + " fps");
        FieldRow("duration", std::to_string(cameraTrack->Duration()) + " s");
    }
    if (particle || trail)
    {
        FieldRow("texture", textureName.empty() ? HexString(particle ? particle->textureCRC : trail->textureCRC) : textureName);
        FieldRow("flags", HexString(particle ? particle->flags : trail->flags));
    }
    if (particle)
    {
        FieldRow("lifetime range", std::to_string(particle->lifetime[0]) + " / " + std::to_string(particle->lifetime[1]) + " s");
        FieldRow("atlas frames", std::to_string(particle->frames.size()));
        FieldRow("atlas playback", std::to_string(particle->framesPerSecond) + " fps");
    }
    if (trail)
    {
        FieldRow("lifetime", std::to_string(trail->lifetime) + " s");
        FieldRow("samples per second", std::to_string(trail->samplesPerSecond));
        FieldRow("subdivisions", std::to_string(trail->subdivisions));
    }
}
