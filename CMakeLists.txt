cmake_minimum_required(VERSION 3.20)

project(Iris VERSION 0.1.0 LANGUAGES C CXX)

include(CTest)
include(cmake/IrisCTest.cmake)

if(IRIS_ENABLE_PHYSX)
    message(FATAL_ERROR "PhysX support was removed. Configure with -DIRIS_ENABLE_PHYSX=OFF.")
endif()
if(IRIS_ENABLE_ENSCAPE_PLUGIN OR IRIS_ENABLE_NPR_PLUGIN OR IRIS_ENABLE_WATER_PLUGIN)
    message(FATAL_ERROR "Render plugins were removed; use the core renderer without plugin options.")
endif()
option(IRIS_ENABLE_VULKAN "Build the optional Vulkan 1.3 bootstrap slice" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# tinyobjloader v1.0.6 predates modern CMake policy declarations. This keeps
# CMake 4.x compatible without weakening this project's own minimum version.
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)

# Shared, content-based module/host identity; unchanged configure inputs reuse it.
include(cmake/IrisBuildIdentity.cmake)

add_library(IrisShaderSourceMaps src/render/ShaderSourceMap.cpp)
target_include_directories(IrisShaderSourceMaps PUBLIC src)
if(MSVC)
    target_compile_options(IrisShaderSourceMaps PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(IrisShaderSourceMaps PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(FetchContent)

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE
)

set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.3
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    glad
    GIT_REPOSITORY https://github.com/Dav1dde/glad.git
    GIT_TAG v2.0.8
    GIT_SHALLOW TRUE
)

set(TINYOBJLOADER_BUILD_TEST_LOADER OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    tinyobjloader
    GIT_REPOSITORY https://github.com/tinyobjloader/tinyobjloader.git
    GIT_TAG v1.0.6
    GIT_SHALLOW TRUE
)

set(TINYEXR_BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
set(TINYEXR_USE_MINIZ ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    tinyexr
    GIT_REPOSITORY https://github.com/syoyo/tinyexr.git
    GIT_TAG v1.0.13
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.7-docking
    GIT_SHALLOW TRUE
)

set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_COLLADA_IMPORTER ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_GLTF_IMPORTER ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    assimp
    GIT_REPOSITORY https://github.com/assimp/assimp.git
    GIT_TAG v6.0.5
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(glfw glm glad tinyobjloader tinyexr imgui assimp)
FetchContent_GetProperties(glad SOURCE_DIR MYRENDERER_GLAD_FETCH_SOURCE_DIR)

if(IRIS_ENABLE_VULKAN)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    # Only C API headers are used; do not build the optional C++20 module.
    set(VULKAN_HEADERS_ENABLE_MODULE OFF CACHE BOOL "Vulkan C++ module is outside the bootstrap slice" FORCE)
    set(VULKAN_HEADERS_ENABLE_TESTS OFF CACHE BOOL "Do not build dependency tests" FORCE)
    set(VULKAN_HEADERS_ENABLE_INSTALL OFF CACHE BOOL "Install only the required license notices" FORCE)
    FetchContent_Declare(iris_vulkan_headers
        URL https://codeload.github.com/KhronosGroup/Vulkan-Headers/zip/refs/tags/v1.3.290
        URL_HASH SHA256=918a8bb31b8312fd649fd1d1826443da870f33f3187c16c4528aa94927409bab)
    FetchContent_MakeAvailable(iris_vulkan_headers)
    add_library(IrisVulkanBootstrap STATIC
        src/vulkan/VulkanBootstrap.cpp
        src/vulkan/VulkanResources.cpp
        src/vulkan/VulkanRaster.cpp
        src/vulkan/VulkanPathTracer.cpp
    )
    target_include_directories(IrisVulkanBootstrap PUBLIC src)
    target_compile_definitions(IrisVulkanBootstrap PRIVATE VK_NO_PROTOTYPES GLFW_INCLUDE_NONE)
    target_link_libraries(IrisVulkanBootstrap PRIVATE Vulkan::Headers glfw)
    add_executable(IrisVulkanSmoke tools/VulkanSmoke.cpp)
    target_include_directories(IrisVulkanSmoke SYSTEM PRIVATE ${glfw_SOURCE_DIR}/deps)
    target_link_libraries(IrisVulkanSmoke PRIVATE IrisVulkanBootstrap)
    foreach(iris_vk_target IrisVulkanBootstrap IrisVulkanSmoke)
        if(MSVC)
            target_compile_options(${iris_vk_target} PRIVATE /W4 /permissive- /utf-8)
        else()
            target_compile_options(${iris_vk_target} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endforeach()
    add_custom_target(vulkan-smoke
        COMMAND $<TARGET_FILE:IrisVulkanSmoke> --output ${CMAKE_CURRENT_BINARY_DIR}/vulkan-smoke
        DEPENDS IrisVulkanSmoke WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    # Real GPU checks are explicit, never silently added to CPU-only CTest.
endif()

add_subdirectory(${glad_SOURCE_DIR}/cmake ${glad_BINARY_DIR}/cmake)
glad_add_library(glad_gl_core_33 REPRODUCIBLE API gl:core=3.3)

add_library(imgui_backend STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui_backend PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(imgui_backend PRIVATE
    GLFW_INCLUDE_NONE
    IMGUI_IMPL_OPENGL_LOADER_GLAD2
)
target_link_libraries(imgui_backend PUBLIC glfw glad_gl_core_33)

add_library(MyRendererPathTracing STATIC
    src/pathtracer/AovDenoiser.cpp
    src/pathtracer/Bvh.cpp
    src/pathtracer/InstancedBvh.cpp
    src/pathtracer/RayGeometry.cpp
    src/pathtracer/SceneSnapshot.cpp
    src/pathtracer/PbrBsdf.cpp
    src/pathtracer/MaterialBsdf.cpp
    src/pathtracer/TileScheduler.cpp
    src/pathtracer/TextureSampling.cpp
    src/pathtracer/EnvironmentSampling.cpp
    src/pathtracer/LightSampling.cpp
    src/pathtracer/ProgressiveRenderer.cpp
    src/pathtracer/AcceptanceScene.cpp
    src/pathtracer/ImageOutput.cpp
    src/pathtracer/ReferenceComparison.cpp
)
target_include_directories(MyRendererPathTracing PUBLIC src)
target_compile_definitions(MyRendererPathTracing PRIVATE
    MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
find_package(Threads REQUIRED)
target_link_libraries(MyRendererPathTracing PUBLIC glm::glm Threads::Threads PRIVATE tinyexr zlibstatic)
if(IRIS_ENABLE_VULKAN)
    target_link_libraries(IrisVulkanBootstrap PUBLIC MyRendererPathTracing)
endif()
target_include_directories(MyRendererPathTracing PRIVATE
    ${assimp_SOURCE_DIR}/contrib/stb
    ${assimp_SOURCE_DIR}/contrib/zlib
    ${assimp_BINARY_DIR}/contrib/zlib
    ${tinyexr_SOURCE_DIR}
)
add_executable(MyRendererReferenceRender tools/ReferenceRender.cpp)
target_link_libraries(MyRendererReferenceRender PRIVATE MyRendererPathTracing)
add_executable(MyRendererInstancingBenchmark EXCLUDE_FROM_ALL tools/InstancingBenchmark.cpp)
target_link_libraries(MyRendererInstancingBenchmark PRIVATE MyRendererPathTracing)
add_executable(MyRendererAdaptiveSamplingBenchmark EXCLUDE_FROM_ALL tools/AdaptiveSamplingBenchmark.cpp)
target_link_libraries(MyRendererAdaptiveSamplingBenchmark PRIVATE MyRendererPathTracing)
add_executable(MyRendererDenoisingExperiment EXCLUDE_FROM_ALL tools/DenoisingExperiment.cpp)
target_link_libraries(MyRendererDenoisingExperiment PRIVATE MyRendererPathTracing)
add_library(MyRendererBatchRuntime STATIC
    src/runtime/BatchRuntime.cpp
    src/runtime/RenderJob.cpp # Raster schema 3 capture contract.
    src/runtime/RasterFrameReport.cpp
    src/asset/BuiltinModels.cpp
    src/io/AssimpImporter.cpp
    src/io/GltfMaterialExtensions.cpp
    src/io/ObjLoader.cpp
    src/pathtracer/SceneLighting.cpp
    src/render/Camera.cpp

    src/scene/Scene.cpp
    src/scene/SceneDocument.cpp
)
target_include_directories(MyRendererBatchRuntime PRIVATE
    "${CMAKE_BINARY_DIR}/generated/$<CONFIG>"
    src
    ${assimp_SOURCE_DIR}/contrib/rapidjson/include
)
target_compile_definitions(MyRendererBatchRuntime PRIVATE
    MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(MyRendererBatchRuntime PUBLIC MyRendererPathTracing PRIVATE
    glm::glm assimp::assimp tinyobjloader glad_gl_core_33
)
if(MSVC)
    target_compile_options(MyRendererBatchRuntime PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(MyRendererBatchRuntime PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(MyRendererBatch tools/IrisBatch.cpp)
target_link_libraries(MyRendererBatch PRIVATE MyRendererBatchRuntime)

add_custom_target(path-tracing-instancing-benchmark
    COMMAND MyRendererInstancingBenchmark
    DEPENDS MyRendererInstancingBenchmark
    COMMENT "Comparing world-space BVH with shared-geometry BLAS/TLAS"
)
add_custom_target(path-tracing-adaptive-benchmark
    COMMAND MyRendererAdaptiveSamplingBenchmark
    DEPENDS MyRendererAdaptiveSamplingBenchmark
    COMMENT "Measuring variance-guided adaptive sampling against uniform SPP"
)
add_custom_target(path-tracing-denoising-experiment
    COMMAND MyRendererDenoisingExperiment
            ${CMAKE_CURRENT_BINARY_DIR}/path-tracing-denoising 64 2048
    DEPENDS MyRendererDenoisingExperiment
    COMMENT "Capturing P0-D low-SPP AOV denoising evidence and metrics"
)
add_custom_target(path-tracing-acceptance
    COMMAND MyRendererReferenceRender ${CMAKE_CURRENT_BINARY_DIR}/path-tracing-acceptance/volume-glass
    DEPENDS MyRendererReferenceRender
)
if(MSVC)
    target_compile_options(MyRendererPathTracing PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(MyRendererPathTracing PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(IrisPostProcess STATIC src/render/PostProcessor.cpp)
target_include_directories(IrisPostProcess PUBLIC src)
target_link_libraries(IrisPostProcess PUBLIC glm::glm PRIVATE glad_gl_core_33)
add_custom_target(IrisPostProcessPlugin DEPENDS IrisPostProcess) # Legacy build entry.

add_executable(MyRenderer
    src/main.cpp

    # Editor and viewport
    src/app/AppIcon.cpp
    src/app/AssetThumbnail.cpp
    src/app/Application.cpp
    src/app/Startup.cpp
    src/app/RasterSequence.cpp
    src/app/CpuPreview.cpp
    src/app/ModelImport.cpp
    src/app/ScenePresets.cpp
    src/app/ApplicationScene.cpp
    src/app/EditorLayout.cpp
    src/app/WorkspacePanel.cpp
    src/app/HierarchyPanel.cpp
    src/app/InspectorPanel.cpp
    src/app/ViewportPanel.cpp
    src/app/TransformGizmo.cpp
    src/app/EditorCommands.cpp
    src/app/EditorAutomation.cpp
    src/app/EditorBenchmark.cpp
    src/app/EditorAcceptance.cpp
    src/app/EditorSession.cpp
    src/app/WorkspaceAssets.cpp
    src/app/WorkspaceProject.cpp
    src/app/WorkspaceFileActions.cpp
    src/app/FileDialog.cpp

    # Shared scene input and snapshots
    src/asset/BuiltinModels.cpp
    src/io/AssimpImporter.cpp
    src/io/GltfMaterialExtensions.cpp
    src/io/ObjLoader.cpp
    src/pathtracer/SceneSnapshotCapture.cpp
    src/pathtracer/SceneLighting.cpp

    # OpenGL passes and Vulkan presentation
    src/render/Camera.cpp
    src/render/EnvironmentMap.cpp
    src/render/GBuffer.cpp
    src/render/GpuModel.cpp
    src/render/Mesh.cpp
    src/render/OpenGlDebug.cpp
    src/render/OpenGlStateCache.cpp
    src/render/RenderTarget.cpp
    src/render/Renderer.cpp
    src/render/OpenGlOpaque.cpp
    src/render/OpenGlShadows.cpp
    src/render/OpenGlTransparency.cpp
    src/render/OpenGlTiming.cpp
    src/render/VulkanPreview.cpp
    src/render/SceneDrawList.cpp
    src/render/Shader.cpp
    src/render/ShadowMap.cpp
    src/render/ShadowCascade.cpp
    src/render/SsaoRenderer.cpp
    src/render/Texture2D.cpp

    src/scene/Scene.cpp
    src/scene/SceneDocument.cpp
)

if(WIN32)
    enable_language(RC)
    set(MYRENDERER_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/iris.ico")
    configure_file(
        src/platform/Iris.rc.in
        "${CMAKE_CURRENT_BINARY_DIR}/Iris.rc"
        @ONLY
    )
    target_sources(MyRenderer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Iris.rc")
    target_include_directories(MyRenderer PRIVATE "${CMAKE_BINARY_DIR}/generated/$<CONFIG>")
    target_link_libraries(MyRenderer PRIVATE comdlg32 shell32 ole32 uuid)
endif()

target_include_directories(MyRenderer PRIVATE
    src
    ${assimp_SOURCE_DIR}/contrib/stb
    ${assimp_SOURCE_DIR}/contrib/rapidjson/include
    ${assimp_SOURCE_DIR}/contrib/zlib
    ${assimp_BINARY_DIR}/contrib/zlib
    ${tinyexr_SOURCE_DIR}
)
target_compile_definitions(MyRenderer PRIVATE
    GLFW_INCLUDE_NONE
    MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(MyRenderer PRIVATE
    glad_gl_core_33
    glfw
    glm::glm
    imgui_backend
    assimp::assimp
    tinyobjloader
    tinyexr
    zlibstatic
    MyRendererPathTracing
    MyRendererBatchRuntime

    IrisPostProcess
)

if(IRIS_ENABLE_VULKAN)
    target_link_libraries(MyRenderer PRIVATE IrisVulkanBootstrap)
    target_compile_definitions(MyRenderer PRIVATE IRIS_HAS_VULKAN=1)
    add_executable(IrisVulkanRasterAcceptance tools/VulkanRasterAcceptance.cpp)
    target_include_directories(IrisVulkanRasterAcceptance SYSTEM PRIVATE ${glfw_SOURCE_DIR}/deps)
    target_link_libraries(IrisVulkanRasterAcceptance PRIVATE IrisVulkanBootstrap MyRendererBatchRuntime glfw)
    add_executable(IrisVulkanRayQueryAcceptance tools/VulkanRayQueryAcceptance.cpp)
    target_include_directories(IrisVulkanRayQueryAcceptance SYSTEM PRIVATE ${glfw_SOURCE_DIR}/deps)
    target_link_libraries(IrisVulkanRayQueryAcceptance PRIVATE IrisVulkanBootstrap MyRendererBatchRuntime glfw)
    add_executable(IrisVulkanPathTracingAcceptance tools/VulkanPathTracingAcceptance.cpp)
    target_link_libraries(IrisVulkanPathTracingAcceptance PRIVATE IrisVulkanBootstrap MyRendererBatchRuntime glfw glad_gl_core_33)
    target_link_libraries(MyRendererBatchRuntime PRIVATE IrisVulkanBootstrap glfw)
    target_compile_definitions(MyRendererBatchRuntime PRIVATE IRIS_HAS_VULKAN=1)
endif()

if(BUILD_TESTING)
    add_executable(IrisPostProcessGpuTests tests/PostProcessGpuTests.cpp
        src/render/RenderTarget.cpp src/render/Shader.cpp)
    target_include_directories(IrisPostProcessGpuTests PRIVATE src
        ${assimp_SOURCE_DIR}/contrib/zlib ${assimp_BINARY_DIR}/contrib/zlib)
    target_link_libraries(IrisPostProcessGpuTests PRIVATE IrisPostProcess IrisShaderSourceMaps glad_gl_core_33 glfw zlibstatic)
    target_compile_definitions(IrisPostProcessGpuTests PRIVATE MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_custom_target(postprocess-gpu-acceptance COMMAND IrisPostProcessGpuTests DEPENDS IrisPostProcessGpuTests)
    add_custom_target(postprocess-plugin-gpu-acceptance DEPENDS postprocess-gpu-acceptance)
endif()

if(BUILD_TESTING)
    add_executable(IrisStatePathsTests tests/StatePathsTests.cpp)
    target_include_directories(IrisStatePathsTests PRIVATE src)
    iris_add_test(NAME iris-state-paths COMMAND IrisStatePathsTests)

    set(COASTAL_COMPARATOR "$<TARGET_FILE:MyRendererImageComparison>")
endif()

add_custom_target(path-tracing-raster-comparison
    COMMAND ${CMAKE_COMMAND}
            -DRENDERER=$<TARGET_FILE:MyRenderer>
            -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/ReferenceComparisonAcceptance.cmake
    DEPENDS MyRenderer
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Capturing the three fixed-camera raster/path-traced/difference acceptance suites"
)

if(MSVC)
    target_compile_options(MyRenderer PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(MyRenderer PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_custom_command(TARGET MyRenderer POST_BUILD
    COMMAND ${CMAKE_COMMAND} "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DDESTINATION_DIR=$<TARGET_FILE_DIR:MyRenderer>"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/SyncRuntimeAssets.cmake
    COMMENT "Synchronizing changed Iris runtime assets"
)

include(cmake/IrisTests.cmake)

add_custom_target(gpu-smoke
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_CPU_PREVIEW=1
            MYRENDERER_CPU_PREVIEW_SCALE=1
            MYRENDERER_CPU_PREVIEW_SPP=1
            MYRENDERER_RENDER_WIDTH=160
            MYRENDERER_RENDER_HEIGHT=120
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/cube.obj
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_ANIMATION_DEMO=1
            MYRENDERER_ANIMATION=1
            MYRENDERER_ANIMATION_TIME=1.0
            MYRENDERER_RENDER_PATH=1
            $<TARGET_FILE:MyRenderer>
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/material_regression.obj
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            MYRENDERER_SCENE_DEMO=1
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/alpha_material_test.gltf
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/glass_material_test.gltf
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            MYRENDERER_RENDER_PATH=1
            MYRENDERER_GBUFFER_DEBUG=0
            MYRENDERER_SSAO=1
            MYRENDERER_TAA=1
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/pbr_material_test.gltf
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            MYRENDERER_RENDER_PATH=1
            MYRENDERER_GBUFFER_DEBUG=0
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/pbr_material_test.gltf
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            MYRENDERER_RENDER_PATH=1
            MYRENDERER_GBUFFER_DEBUG=0
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/glass_material_test.gltf
    # The analytic sky lights the scene itself now, so its per-channel key light has to survive a
    # real context in both shading paths rather than only in the model tests. The fixture enables
    # aerial perspective, so these also compile the compositor's segment integration.
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            MYRENDERER_RENDER_PATH=1
            MYRENDERER_LIGHT_STRESS=1
            MYRENDERER_LOCAL_LIGHT_TIER=2
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/cube.obj
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=4
            MYRENDERER_RENDER_PATH=0
            MYRENDERER_INSTANCE_STRESS=1
            MYRENDERER_INSTANCE_OPTIMIZATION=1
            MYRENDERER_FRUSTUM_CULLING=1
            MYRENDERER_LOD=1
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/sphere.obj
    COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_MSAA=1
            MYRENDERER_RECOVERY_TEST=${CMAKE_CURRENT_SOURCE_DIR}/assets/models/does_not_exist.obj
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/cube.obj
    DEPENDS MyRenderer
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Running Iris with a real OpenGL context"
)

# Keep internal target names stable for existing build scripts.
set_target_properties(MyRenderer PROPERTIES OUTPUT_NAME Iris)
set_target_properties(MyRendererBatch PROPERTIES OUTPUT_NAME IrisBatch)

include(cmake/IrisInstall.cmake)

# Real-context inspection: unchanged scene pixels, GL state and resource lifetime.
add_custom_target(gpu-buffer-preview-acceptance
    COMMAND ${CMAKE_COMMAND} -E env
        MYRENDERER_SMOKE_TEST=1 MYRENDERER_RENDER_PATH=1 MYRENDERER_SSAO=1
        MYRENDERER_RENDER_WIDTH=320 MYRENDERER_RENDER_HEIGHT=180
        MYRENDERER_BUFFER_PREVIEW_ACCEPTANCE=1
        $<TARGET_FILE:MyRenderer> ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/pbr_material_test.gltf
    COMMAND ${CMAKE_COMMAND} -E env
        MYRENDERER_SMOKE_TEST=1 MYRENDERER_RENDER_PATH=1 MYRENDERER_SSAO=1
        MYRENDERER_RENDER_WIDTH=320 MYRENDERER_RENDER_HEIGHT=180
        MYRENDERER_BUFFER_DRAWER_INTERACTION=1
        $<TARGET_FILE:MyRenderer> ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/pbr_material_test.gltf
    DEPENDS MyRenderer WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Checking real GPU buffer inspection state, pixels and resource lifecycle")
add_custom_target(buffer-preview-capture
    COMMAND ${CMAKE_COMMAND} -DRENDERER=$<TARGET_FILE:MyRenderer>
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR} -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/buffer-previews
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/BufferPreviewCapture.cmake
    DEPENDS MyRenderer WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Capturing real channel PNGs and compact editor inspection states")
add_custom_target(light-entity-acceptance
    COMMAND ${CMAKE_COMMAND} -DRENDERER=$<TARGET_FILE:MyRenderer>
        -DBATCH=$<TARGET_FILE:MyRendererBatch> -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/light-entities -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/LightEntityAcceptance.cmake
    DEPENDS MyRenderer MyRendererBatch WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Checking scene light entities and rendering compatibility")

# Labels and executable branding apply after every project target/test exists.
get_property(iris_shader_consumers DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(iris_shader_consumer IN LISTS iris_shader_consumers)
    get_target_property(iris_shader_sources ${iris_shader_consumer} SOURCES)
    foreach(iris_shader_source IN LISTS iris_shader_sources)
        if(iris_shader_source MATCHES "(^|/)Shader.cpp$")
            target_link_libraries(${iris_shader_consumer} PRIVATE IrisShaderSourceMaps)
            break()
        endif()
    endforeach()
endforeach()
include(cmake/IrisVerification.cmake)
