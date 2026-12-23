#include "app/EditorAutomation.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include "app/EditorDomain.h"
#include "app/StatePaths.h"
#include <fstream>
#include <iomanip>
#include "pathtracer/SceneSnapshotCapture.h"

bool Application::runLightEntityAcceptance(const std::filesystem::path& directory) {
    try {
        const auto check = [](bool ok, const char* message) {
            if (!ok) throw std::runtime_error(message);
        };
        std::filesystem::create_directories(directory);
        const auto normalization = glm::scale(glm::mat4(1), glm::vec3(modelNormalizationScale_)) *
                                   glm::translate(glm::mat4(1), -modelCenter_);
        syncSceneEntities(normalization);
        rendererSettings_.localLights.clear();
        rendererSettings_.ambientStrength = 0.02f;
        rendererSettings_.diffuseStrength = rendererSettings_.specularStrength = 1.0f;
        rendererSettings_.lightDirection = glm::vec3(0, 1, 0);
        camera_.setOrbitPose(glm::vec3(0, 0.25f, 0), -34, 22, 6.7f, 48);
        rendererSettings_.pbrEnabled = true;
        rendererSettings_.iblEnabled = false;
        rendererSettings_.showGrid = rendererSettings_.showAxes = false;
        rendererSettings_.skyboxEnabled = false;
        rendererSettings_.ssaoEnabled = false;
        auto submit = [&](EditorCommand command) {
            editorSession_.request(std::move(command));
            processEditorCommands();
        };
        submit(EditorCommand{EditorCommandType::AddLightEntity, 0U, 0U});
        const auto point = selectedSceneEntity_;
        check(scene_.find(point) && scene_.find(point)->light &&
                  scene_.find(point)->light->type == LocalLightType::Point,
              "point creation failed");
        auto settings = *scene_.find(point)->light;
        settings.color = glm::vec3(1.0f, 0.56f, 0.2f);
        settings.intensity = 65;
        EditorCommand edit{EditorCommandType::SetLightEntitySettings, point};
        edit.light = EditorDomain::captureLightEntitySettings(settings);
        submit(edit);
        EditorCommand pose{EditorCommandType::SetEntityTransform, point};
        pose.transform.translation = {1.0f, 1.6f, 1.0f};
        submit(pose);
        const auto group = scene_.createEntity("Light rig");
        scene_.find(group)->transform.translation.x = 0.3f;
        submit(EditorCommand{EditorCommandType::SetEntityParent, point, group});
        scene_.updateWorldTransforms();
        check(std::abs(scene_.buildLocalLights()[0].position.x - 1.3f) < 1e-5f, "parent light transform failed");
        submit(EditorCommand{EditorCommandType::AddLightEntity, 0U, 1U});
        const auto spot = selectedSceneEntity_;
        settings = *scene_.find(spot)->light;
        settings.color = glm::vec3(0.25f, 0.65f, 1.0f);
        settings.range = 3.5f;
        settings.intensity = 85;
        settings.outerAngleDegrees = 28;
        edit = EditorCommand{EditorCommandType::SetLightEntitySettings, spot};
        edit.light = EditorDomain::captureLightEntitySettings(settings);
        submit(edit);
        pose = EditorCommand{EditorCommandType::SetEntityTransform, spot};
        pose.transform.translation = {-0.9f, 1.8f, 0.15f};
        submit(pose);
        auto bad = edit;
        bad.light.range = -1;
        submit(bad);
        check(scene_.find(spot)->light->range == 3.5f, "invalid command mutated light");
        submit(EditorCommand{EditorCommandType::DuplicateEntity, spot});
        const auto duplicate = selectedSceneEntity_;
        check(duplicate != spot && scene_.lightEntityCount() == 3, "light duplicate failed");
        submit(EditorCommand{EditorCommandType::DeleteEntity, duplicate});
        check(scene_.lightEntityCount() == 2, "light delete failed");
        submit(EditorCommand{EditorCommandType::SetEntityVisibility, point, 0U, false});
        check(scene_.buildLocalLights().size() == 1, "disabled light remained active");
        submit(EditorCommand{EditorCommandType::SetEntityVisibility, point, 0U, true});
        scene_.updateWorldTransforms();
        auto document = captureSceneDocument();
        std::string error;
        check(saveSceneTo(directory / "entities.myscene"), "entity scene save failed");
        auto legacy = document;
        legacy.renderer.localLights = resolveSceneLocalLights(document);
        for (auto& entity : legacy.entities) entity.light.reset();
        check(saveSceneDocument(directory / "legacy.myscene", legacy, error), "legacy comparison save failed");
        auto off = document;
        for (auto& entity : off.entities)
            if (entity.light) entity.visible = false;
        check(saveSceneDocument(directory / "disabled.myscene", off, error), "disabled comparison save failed");
        auto invalid = document;
        for (auto& entity : invalid.entities)
            if (entity.light) {
                entity.light->range = -1;
                break;
            }
        check(!saveSceneDocument(directory / "invalid.myscene", invalid, error), "invalid parameters saved");
        check(openScene(directory / "entities.myscene"), "saved entity scene reopen failed");
        check(scene_.find(spot) && scene_.find(spot)->light && scene_.lightEntityCount() == 2,
              "reopen lost lights");
        selectEntity(spot);
        const auto renderLights = scene_.buildLocalLights();
        check(renderLights.size() == 2 &&
                  glm::length(renderLights[0].position - legacy.renderer.localLights[0].position) < 1e-5f,
              "GUI and batch logical lighting differ");
        std::cout << "Light entity command/persistence acceptance: PASS\n";
        return true;
    } catch (const std::exception& error) {
        std::cerr << "Light entity acceptance: " << error.what() << '\n';
        return false;
    }
}

bool Application::editorInteractionRegression() {
    const auto originalScene = scene_;
    const auto originalSettings = rendererSettings_;
    const auto originalSession = editorSession_;
    const auto originalCamera = camera_.orbitState();
    const auto originalSelection = selectedSceneEntity_;
    const auto originalEdits = editedEntities_;
    const auto originalPosition = modelPosition_;
    const auto originalRotation = modelRotationDegrees_;
    const auto originalScale = modelScale_;
    const int originalMode = viewportRenderMode_;
    const auto restore = [&] {
        scene_ = originalScene;
        rendererSettings_ = originalSettings;
        editorSession_ = originalSession;
        camera_.setOrbitState(originalCamera);
        selectedSceneEntity_ = originalSelection;
        editedEntities_ = originalEdits;
        modelPosition_ = originalPosition;
        modelRotationDegrees_ = originalRotation;
        modelScale_ = originalScale;
        viewportRenderMode_ = originalMode;
        cpuPreviewRestartRequested_ = true;
    };
    const auto check = [](bool valid, const char* message) {
        if (!valid) throw std::runtime_error(message);
    };
    try {
        check(!scene_.entities().empty(), "Core editor test requires a loaded model");
        const auto id = scene_.entities().front().id;
        const auto transform = scene_.find(id)->transform;
        EditorCommand move{EditorCommandType::SetEntityTransform, id};
        move.transform.translation = {transform.translation.x + .25f, transform.translation.y,
                                      transform.translation.z};
        move.transform.rotationDegrees = {transform.rotationDegrees.x, transform.rotationDegrees.y,
                                          transform.rotationDegrees.z};
        move.transform.scale = {transform.scale.x, transform.scale.y, transform.scale.z};
        editorSession_.request(move);
        processEditorCommands();
        check(std::abs(scene_.find(id)->transform.translation.x - move.transform.translation.x) < 1e-5f,
              "Core transform command did not apply");
        check(editedEntities_.count(id) == 1, "Transform edit was not recorded without scene lights");
        const auto accepted = scene_.find(id)->transform.translation;
        move.transform.translation.x = std::numeric_limits<float>::quiet_NaN();
        editorSession_.request(move);
        processEditorCommands();
        check(scene_.find(id)->transform.translation == accepted, "Invalid transform changed the scene");
        const auto lightCount = scene_.lightEntityCount();
        editorSession_.request(EditorCommand{EditorCommandType::AddLightEntity});
        processEditorCommands();
        check(scene_.lightEntityCount() == lightCount + 1, "Core light command did not add a light");
        for (const auto backend : {EditorRenderBackend::Raster, EditorRenderBackend::CpuPathTraced,
                                   EditorRenderBackend::VulkanRaster, EditorRenderBackend::GpuPathTraced}) {
            editorSession_.requestBackend(backend);
            processEditorCommands();
            check(editorSession_.backend() == backend, "Retained backend selection failed");
        }
        editorSession_.request(EditorCommand{EditorCommandType::FrameCamera, 0U,
                                             static_cast<std::uint64_t>(EditorCameraFrameTarget::Model)});
        processEditorCommands();
        check(camera_.orbitState().target == modelPosition_, "Frame model missed its target");
        editorSession_.request(EditorCommand{EditorCommandType::FrameCamera, 0U, 999U});
        processEditorCommands();
        check(camera_.orbitState().target == modelPosition_, "Invalid frame command changed camera");
        const auto count = scene_.size();
        const auto memory = renderer_->estimatedRenderMemoryBytes();
        const auto directory = iris::stateDirectory() / "editor-rejection";
        std::filesystem::create_directories(directory);
        const auto retired = directory / "retired.myscene";
        {
            std::ofstream file(retired);
            file << R"({"format":"MyRendererScene","version":2,"renderer":{"waterEnabled":true},"entities":[]})";
        }
        check(!openScene(retired), "Retired water scene was accepted");
        check(scene_.size() == count && renderer_->estimatedRenderMemoryBytes() == memory,
              "Rejected scene changed authored state or GPU resources");
        restore();
        std::cout << "Core editor transforms/lights/four backend choices/transactional retired input: PASS\n";
        return true;
    } catch (const std::exception& error) {
        restore();
        std::cerr << "Core editor acceptance: " << error.what() << '\n';
        return false;
    }
}

void Application::checkGpuPreview(const RendererSettings& previewSettings) {
    const bool guideCutTest = std::getenv("IRIS_GPU_PT_GUIDE_CUT_TEST") != nullptr;
    int& guideCutPhase = guideCutInput_.phase;
    if (guideCutTest) {
        const auto samples = renderer_->gpuPathTracedSamples();
        if (samples && *samples >= 2 && guideCutPhase == 1) {
            camera_.pan(12, 0);
            guideCutPhase = 2;
        } else if (samples && *samples > 0 && guideCutPhase == 2) {
            const auto* guides = renderer_->gpuTemporalGuides();
            if (*samples != 1 || !guides || !guides->historyValid)
                throw std::runtime_error("Smooth pan did not preserve guide history before Frame cut");
            if (previewSettings.gpuTemporalDenoise && !renderer_->vulkanStatistics().temporalAccepted)
                throw std::runtime_error("Smooth pan lost temporal accumulation");
            std::cout << "GPU PT smooth pan guide history valid=1 PASS" << std::endl;
            guideCutPhase = 3;
        } else if (samples && *samples > 0 && guideCutPhase == 5) {
            const auto* guides = renderer_->gpuTemporalGuides();
            if (*samples != 1 || !guides || guides->historyValid)
                throw std::runtime_error("Frame button reused history across a translation-only camera cut");
            if (previewSettings.gpuTemporalDenoise && renderer_->vulkanStatistics().temporalAccepted)
                throw std::runtime_error("Frame cut accepted temporal history");
            std::cout << "GPU PT actual Frame translation-only cut history valid=0 PASS" << std::endl;
            guideCutPhase = 6;
            glfwSetWindowShouldClose(window_, GLFW_TRUE);
        }
    }
    if (std::getenv("IRIS_GPU_PT_HISTORY_TEST")) {
        static int phase = 0;
        const auto samples = renderer_->gpuPathTracedSamples();
        if (samples && *samples > 0 && phase % 2 == 1) {
            if (*samples != 1) throw std::runtime_error("GPU PT history did not restart at 1 SPP");
            const char* input = phase == 1   ? "camera"
                                : phase == 3 ? "seed"
                                : phase == 5 ? "light"
                                : phase == 7 ? "tint"
                                             : "entity";
            std::cout << "GPU PT history reset: " << input << " -> 1 SPP PASS\n";
            ++phase;
            if (std::getenv("IRIS_GPU_PT_GUIDES")) {
                const auto* guides = renderer_->gpuTemporalGuides();
                if (!guides || guides->historyValid != (phase == 2))
                    throw std::runtime_error("GPU PT guide history did not follow camera/seed/light/tint inputs");
                std::cout << "GPU PT guide history: " << input << " valid=" << guides->historyValid << " PASS\n";
            }
            if (phase == (std::getenv("IRIS_GPU_PT_GUIDES") ? 10 : 8)) glfwSetWindowShouldClose(window_, GLFW_TRUE);
        }
        if (samples && *samples >= 8 && phase % 2 == 0 && phase < (std::getenv("IRIS_GPU_PT_GUIDES") ? 10 : 8)) {
            if (phase == 0)
                camera_.orbit(.04f, 0);
            else if (phase == 2)
                ++rendererSettings_.gpuPathTracingSeed;
            else if (phase == 4)
                rendererSettings_.lightDirection.x += .2f;
            else {
                auto* entity = scene_.find(2);
                if (!entity) throw std::runtime_error("GPU PT history fixture requires entity 2");
                if (phase == 6)
                    entity->tint.r *= .8f;
                else
                    entity->id = 1002; // Same geometry/pose/tint: exercise the identity-only key input.
            }
            ++phase;
        }
    }
    if (const char* destination = std::getenv("IRIS_GPU_PT_EXPORT")) {
        const auto samples = renderer_->gpuPathTracedSamples();
        if (std::getenv("IRIS_GPU_PT_SPATIAL_UI_TEST") && samples &&
            *samples >= static_cast<unsigned>(previewSettings.gpuPathTracingSpp)) {
            auto& input = spatialInput_;
            if (*samples != static_cast<unsigned>(previewSettings.gpuPathTracingSpp))
                throw std::runtime_error("Spatial toggle advanced sampling");
            if (input.phase == 0) {
                if (previewSettings.gpuSpatialDenoise) throw std::runtime_error("Spatial UI test must start Raw");
                input.phase = 1;
            } else if ((input.phase == 2 || input.phase == 4 || input.phase == 6) &&
                       renderer_->vulkanStatistics().displayUploads) {
                if (input.phase != 4 && renderer_->vulkanStatistics().spatialDispatches == 0)
                    throw std::runtime_error("Spatial UI did not dispatch filter");
                if (input.phase == 4) {
                    std::string error;
                    if (!renderer_->saveScreenshot(
                            std::filesystem::u8path(std::string(destination) + "-raw-viewport.png"), error))
                        throw std::runtime_error(error);
                }
                ++input.phase;
            }
        }
        if (std::getenv("IRIS_GPU_PT_TEMPORAL_UI_TEST") && samples &&
            *samples >= static_cast<unsigned>(previewSettings.gpuPathTracingSpp)) {
            auto& input = spatialInput_;
            if (*samples != static_cast<unsigned>(previewSettings.gpuPathTracingSpp))
                throw std::runtime_error("Temporal toggle advanced sampling");
            if (input.phase == 0) {
                if (previewSettings.gpuTemporalDenoise)
                    throw std::runtime_error("Temporal UI test must start disabled");
                input.phase = 1;
            } else if ((input.phase == 2 || input.phase == 4 || input.phase == 6) &&
                       renderer_->vulkanStatistics().displayUploads) {
                if (input.phase == 2 && input.temporalMotionPhase == 0) {
                    camera_.pan(12, 0);
                    input.temporalMotionPhase = 1;
                } else {
                    const auto& stats = renderer_->vulkanStatistics();
                    if (input.phase != 4 && !stats.temporalDispatches)
                        throw std::runtime_error("Temporal UI did not dispatch");
                    if (input.phase == 2) {
                        if (stats.temporalAccepted < 1000)
                            throw std::runtime_error("Temporal UI pan did not accept history");
                        const auto exportImage = [&](const pathtracer::RenderImage* image, const char* suffix) {
                            pathtracer::writeRenderOutput(
                                *image, pathtracer::RenderOutput::Beauty,
                                std::filesystem::u8path(std::string(destination) + suffix),
                                {pathtracer::RenderFileFormat::Png, pathtracer::RenderFileFormat::OpenExr});
                        };
                        exportImage(renderer_->gpuPathTracedImage(), "-motion-raw");
                        exportImage(renderer_->gpuAccumulatedImage(), "-motion-accumulated");
                        if (previewSettings.gpuSpatialDenoise)
                            exportImage(renderer_->gpuSpatialImage(), "-motion-denoised");
                        std::cout << "GPU PT temporal actual pan accepted=" << stats.temporalAccepted << " PASS\n";
                        input.temporalMotionPhase = 2;
                    }
                    if (input.phase == 6 && stats.temporalAccepted)
                        throw std::runtime_error("Reenabled temporal UI reused old history");
                    std::string error;
                    if (!renderer_->saveScreenshot(std::filesystem::u8path(std::string(destination) +
                                                                           "-temporal-toggle-" +
                                                                           std::to_string(input.phase) + ".png"),
                                                   error))
                        throw std::runtime_error(error);
                    std::cout << "GPU PT temporal workspace phase " << input.phase << " actual GL upload PASS\n";
                    ++input.phase;
                }
            }
        }
        if (samples && *samples >= static_cast<unsigned>(previewSettings.gpuPathTracingSpp) &&
            (!(std::getenv("IRIS_GPU_PT_SPATIAL_UI_TEST") || std::getenv("IRIS_GPU_PT_TEMPORAL_UI_TEST")) ||
             spatialInput_.phase == 7)) {
            const auto* image = renderer_->gpuPathTracedImage();
            pathtracer::writeRenderOutput(
                *image, pathtracer::RenderOutput::Beauty, std::filesystem::u8path(destination),
                {pathtracer::RenderFileFormat::Png, pathtracer::RenderFileFormat::OpenExr});
            if (previewSettings.gpuTemporalDenoise) {
                const auto* accumulated = renderer_->gpuAccumulatedImage();
                pathtracer::writeRenderOutput(
                    *accumulated, pathtracer::RenderOutput::Beauty,
                    std::filesystem::u8path(std::string(destination) + "-accumulated-beauty"),
                    {pathtracer::RenderFileFormat::Png, pathtracer::RenderFileFormat::OpenExr});
                std::cout << "GPU PT temporal workspace export PASS: SPP=" << accumulated->completedSamples << "\n";
            }
            if (previewSettings.gpuSpatialDenoise) {
                const auto* spatial = renderer_->gpuSpatialImage();
                pathtracer::writeRenderOutput(
                    *spatial, pathtracer::RenderOutput::Beauty,
                    std::filesystem::u8path(std::string(destination) + "-denoised-beauty"),
                    {pathtracer::RenderFileFormat::Png, pathtracer::RenderFileFormat::OpenExr});
                std::string error;
                if (!renderer_->saveScreenshot(
                        std::filesystem::u8path(std::string(destination) + "-spatial-viewport.png"), error))
                    throw std::runtime_error(error);
                std::cout << "GPU PT spatial workspace export PASS: SPP=" << spatial->completedSamples << "\n";
            }
            // A requested workspace capture must show the completed accumulation.
            if (!pendingEditorScreenshotPath_.empty()) pendingEditorScreenshotWarmupFrames_ = 0;
            if (!pendingScreenshotPath_.empty()) pendingScreenshotWarmupFrames_ = 0;
            std::cout << "GPU PT workspace export PASS: SPP=" << image->completedSamples << "\n";
            glfwSetWindowShouldClose(window_, GLFW_TRUE);
            if (std::getenv("IRIS_GPU_PT_GUIDES")) {
                const auto* guides = renderer_->gpuTemporalGuides();
                if (!guides || guides->width != image->width || guides->height != image->height)
                    throw std::runtime_error("GPU PT workspace guide extent mismatch");
                auto displayPath = std::filesystem::u8path(destination);
                displayPath += "-viewport.png";
                std::string displayError;
                if (!renderer_->saveScreenshot(displayPath, displayError)) throw std::runtime_error(displayError);
                std::cout << "GPU PT workspace guides PASS: " << guides->width << "x" << guides->height
                          << " frame=" << guides->frame << " history=" << guides->historyValid
                          << " bytes=" << guides->allocatedBytes << " gpuMs=" << guides->gpuMilliseconds << "\n";
            }
        }
    }
}

void Application::Automation::updateLightStream() {
    // Opt-in acceptance probe: schedule input by wall time, independent of the
    // number of rendered frames. This is not a physical mouse latency measure.
    if (lightStreamPath) {
        const auto samples = app.renderer_->gpuPathTracedSamples();
        if (lightStream.start < 0 && samples && *samples >= 4) {
            lightStream.start = glfwGetTime();
            lightStream.report.open(std::filesystem::u8path(lightStreamPath));
            if (!lightStream.report) throw std::runtime_error("Cannot write light stream report");
            lightStream.report << "seconds,tick,inputGeneration,previewGeneration,previewTick,ageMs,spp,renderMs,"
                                  "uploads,initialized,asChanges\n";
        }
        if (lightStream.start >= 0) {
            lightStream.tick = std::min(600, static_cast<int>((glfwGetTime() - lightStream.start) * 60));
            const float t = lightStream.tick / 60.f;
            app.rendererSettings_.lightDirection = glm::vec3(.8f * std::sin(.7f * t), -1, .7f * std::cos(.7f * t));
        }
        lightStream.frameStart = glfwGetTime();
    }
}

void Application::Automation::capturePresentation(const Camera& previewCamera,
                                                  const RendererSettings& previewSettings) {
    if (presentationSnapshotCaptured) return;
    if (const char* destination = std::getenv("MYRENDERER_PRESENTATION_SNAPSHOT")) {
        // This diagnostic freezes presentation, not authoring. Restrict it
        // to the entity-free natural scene until runtime entities are exported.
        if (!app.scene_.entities().empty())
            throw std::runtime_error("Presentation snapshot requires an entity-free scene");
        auto document = app.captureSceneDocument();
        document.camera = previewCamera.orbitState();
        document.renderer = previewSettings;
        document.moduleId.clear();
        document.moduleParameters.clear();
        document.playback.animationPlaying = false;
        document.playback.animationTimeSeconds = previewSettings.water.timeSeconds;
        std::string error;
        if (!saveSceneDocument(std::filesystem::u8path(destination), document, error))
            throw std::runtime_error("Presentation snapshot failed: " + error);
        presentationSnapshotCaptured = true;
        std::cout << "Saved actual presentation snapshot: " << destination << '\n';
    }
}

void Application::Automation::checkLightStream() {
    if (lightStreamPath && lightStream.start >= 0) {
        const auto& s = app.renderer_->vulkanStatistics();
        const double now = glfwGetTime();
        lightStream.inputs.emplace(s.inputGeneration, lightStream.tick);
        const auto it = lightStream.inputs.find(s.previewGeneration);
        const int shown = it == lightStream.inputs.end() ? -1 : it->second;
        const auto samples = app.renderer_->gpuPathTracedSamples();
        if (lightStream.inputs.at(s.inputGeneration) != lightStream.tick &&
            (samples.value_or(0) != 0 || app.renderer_->gpuPathTracedImage() ||
             app.renderer_->gpuAccumulatedImage() || app.renderer_->gpuSpatialImage()))
            throw std::runtime_error("Pending light update exposed an old final image");
        lightStream.report << std::setprecision(12) << now - lightStream.start << ',' << lightStream.tick << ','
                           << s.inputGeneration << ',' << s.previewGeneration << ',' << shown << ','
                           << (shown < 0 ? -1 : (now - lightStream.start - shown / 60.) * 1000) << ','
                           << samples.value_or(0) << ',' << (now - lightStream.frameStart) * 1000 << ','
                           << s.displayUploads << ',' << s.backendInitializedThisFrame << ','
                           << s.dispatchBlasBuilds + s.dispatchTlasBuilds + s.dispatchTlasUpdates << '\n';
        if (lightStream.tick == 600 && samples && *samples >= 4) {
            const auto* image = app.renderer_->gpuPathTracedImage();
            if (!image) throw std::runtime_error("Final light stream image unavailable");
            pathtracer::writeRenderOutput(
                *image, pathtracer::RenderOutput::Beauty,
                std::filesystem::u8path(std::string(lightStreamPath) + "-final"),
                {pathtracer::RenderFileFormat::Png, pathtracer::RenderFileFormat::OpenExr});
            lightStream.report.close();
            std::cout << "Light stream final4SPP PASS\n";
            glfwSetWindowShouldClose(app.window_, GLFW_TRUE);
        }
        if (now - lightStream.start > 40) throw std::runtime_error("Light stream final input starved");
    }
}
