if(BUILD_TESTING)
    add_executable(MyRendererRenderJobTests tests/RenderJobTests.cpp)

    target_link_libraries(MyRendererRenderJobTests PRIVATE MyRendererBatchRuntime)
    target_compile_definitions(MyRendererRenderJobTests PRIVATE
        MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    if(MSVC)
        target_compile_options(MyRendererRenderJobTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererRenderJobTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME render-job-runtime COMMAND MyRendererRenderJobTests)

    iris_add_test(
        NAME batch-output-override
        COMMAND ${CMAKE_COMMAND}
                -DBATCH=$<TARGET_FILE:MyRendererBatch>
                -DJOB=${CMAKE_CURRENT_SOURCE_DIR}/assets/renderjobs/02_cpu_openexr.renderjob
                -DMULTI_JOB=${CMAKE_CURRENT_SOURCE_DIR}/assets/renderjobs/01_cpu_reference.renderjob
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/batch-output-override-test
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/BatchOutputOverrideTest.cmake
    )

    add_executable(MyRendererRasterCaptureTests tests/RasterCaptureTests.cpp)
    target_link_libraries(MyRendererRasterCaptureTests PRIVATE MyRendererBatchRuntime glad_gl_core_33)
    target_compile_definitions(MyRendererRasterCaptureTests PRIVATE MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(MSVC)
        target_compile_options(MyRendererRasterCaptureTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererRasterCaptureTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME raster-capture-contract COMMAND MyRendererRasterCaptureTests)

    add_executable(MyRendererEditorSessionTests
        tests/EditorSessionTests.cpp
        src/app/EditorSession.cpp
    )
    target_include_directories(MyRendererEditorSessionTests PRIVATE src)
    target_link_libraries(MyRendererEditorSessionTests PRIVATE glm::glm)
    if(MSVC)
        target_compile_options(MyRendererEditorSessionTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererEditorSessionTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME editor-session COMMAND MyRendererEditorSessionTests)

    add_executable(MyRendererCameraNavigationTests
        tests/CameraNavigationTests.cpp
        src/render/Camera.cpp
    )
    target_include_directories(MyRendererCameraNavigationTests PRIVATE src)
    target_link_libraries(MyRendererCameraNavigationTests PRIVATE glm::glm)
    if(MSVC)
        target_compile_options(MyRendererCameraNavigationTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererCameraNavigationTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME camera-navigation COMMAND MyRendererCameraNavigationTests)

    # Cascade fitting is pure matrix math, so it is verified without an OpenGL context: the split
    # scheme, the sub-frustum corners, the box containment and the texel-grid stability are the
    # parts of a CSM that go wrong silently.
    add_executable(MyRendererShadowCascadeTests
        tests/ShadowCascadeTests.cpp
        src/render/ShadowCascade.cpp
    )
    target_link_libraries(MyRendererShadowCascadeTests PRIVATE glm::glm)
    target_include_directories(MyRendererShadowCascadeTests PRIVATE src)
    if(MSVC)
        target_compile_options(MyRendererShadowCascadeTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererShadowCascadeTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME shadow-cascade-fitting COMMAND MyRendererShadowCascadeTests)

    # The CPU reference raymarcher is the golden value the GPU march is checked against, so its own
    # contracts are tested separately from the analytic sky it shares a density field with.

    add_executable(MyRendererTimelineTests tests/TimelineTests.cpp)
    target_include_directories(MyRendererTimelineTests PRIVATE src)
    if(MSVC)
        target_compile_options(MyRendererTimelineTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererTimelineTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME runtime-timeline COMMAND MyRendererTimelineTests)

    add_executable(MyRendererWorkspaceAssetsTests
        tests/WorkspaceAssetsTests.cpp
        src/app/WorkspaceAssets.cpp
        src/app/WorkspaceProject.cpp
        )
    target_include_directories(MyRendererWorkspaceAssetsTests PRIVATE src)
    target_include_directories(MyRendererWorkspaceAssetsTests SYSTEM PRIVATE ${assimp_SOURCE_DIR}/contrib/rapidjson/include)
    if(MSVC)
        target_compile_options(MyRendererWorkspaceAssetsTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererWorkspaceAssetsTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME workspace-assets COMMAND MyRendererWorkspaceAssetsTests)

    add_executable(IrisWorkspaceFileActionsTests tests/WorkspaceFileActionsTests.cpp src/app/WorkspaceFileActions.cpp)
    target_include_directories(IrisWorkspaceFileActionsTests PRIVATE src)
    if(MSVC)
        target_compile_options(IrisWorkspaceFileActionsTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(IrisWorkspaceFileActionsTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(WIN32)
        target_link_libraries(IrisWorkspaceFileActionsTests PRIVATE shell32)
    endif()
    iris_add_test(NAME workspace-file-actions COMMAND IrisWorkspaceFileActionsTests)

    add_executable(IrisShaderSourceMapTests tests/ShaderSourceMapTests.cpp)
    target_link_libraries(IrisShaderSourceMapTests PRIVATE IrisShaderSourceMaps)
    iris_add_test(NAME shader-scene-source-map COMMAND IrisShaderSourceMapTests)

    add_executable(MyRendererAssetThumbnailTests
        tests/AssetThumbnailTests.cpp
        src/app/AssetThumbnail.cpp
        src/app/WorkspaceAssets.cpp
        )
    target_include_directories(MyRendererAssetThumbnailTests PRIVATE src)
    target_include_directories(MyRendererAssetThumbnailTests SYSTEM PRIVATE ${assimp_SOURCE_DIR}/contrib/rapidjson/include)
    target_compile_definitions(MyRendererAssetThumbnailTests PRIVATE
        MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(MyRendererAssetThumbnailTests PRIVATE
        MyRendererBatchRuntime glad_gl_core_33)
    if(MSVC)
        target_compile_options(MyRendererAssetThumbnailTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererAssetThumbnailTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME asset-thumbnails COMMAND MyRendererAssetThumbnailTests)
    add_custom_target(asset-thumbnail-layout-acceptance
        COMMAND ${CMAKE_COMMAND} -E env
            MYRENDERER_SMOKE_TEST=1
            MYRENDERER_ASSET_THUMBNAIL_ACCEPTANCE=1
            MYRENDERER_EDITOR_WINDOW_WIDTH=1100
            MYRENDERER_EDITOR_WINDOW_HEIGHT=680
            MYRENDERER_EDITOR_SCREENSHOT=${CMAKE_CURRENT_BINARY_DIR}/asset-thumbnail-layout-1100x680.png
            $<TARGET_FILE:MyRenderer>
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/scenes/fixtures/01_multi_model_hierarchy.myscene
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Checking raster thumbnail upload and the 1100x680 editor layout"
    )

    add_executable(MyRendererAssetTests
        tests/AssetImportTests.cpp
        src/io/AssimpImporter.cpp
        src/io/GltfMaterialExtensions.cpp
        src/io/ObjLoader.cpp
    )
    target_include_directories(MyRendererAssetTests PRIVATE
        src
        ${assimp_SOURCE_DIR}/contrib/rapidjson/include
    )
    target_compile_definitions(MyRendererAssetTests PRIVATE
        MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(MyRendererAssetTests PRIVATE
        glm::glm
        assimp::assimp
        tinyobjloader
    )
    if(MSVC)
        target_compile_options(MyRendererAssetTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererAssetTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME asset-import COMMAND MyRendererAssetTests)

    add_executable(MyRendererSceneTests
        tests/SceneDrawListTests.cpp
        src/render/SceneDrawList.cpp
    )
    target_include_directories(MyRendererSceneTests PRIVATE src)
    target_link_libraries(MyRendererSceneTests PRIVATE glm::glm)
    if(MSVC)
        target_compile_options(MyRendererSceneTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererSceneTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME scene-draw-list COMMAND MyRendererSceneTests)

    add_executable(MyRendererSceneGraphTests
        tests/SceneTests.cpp
        src/scene/Scene.cpp
    )
    target_include_directories(MyRendererSceneGraphTests PRIVATE src)
    target_link_libraries(MyRendererSceneGraphTests PRIVATE glm::glm)
    if(MSVC)
        target_compile_options(MyRendererSceneGraphTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererSceneGraphTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME scene-graph COMMAND MyRendererSceneGraphTests)

    add_executable(MyRendererSceneDocumentTests
        tests/SceneDocumentTests.cpp
        src/scene/SceneDocument.cpp
    )
    target_include_directories(MyRendererSceneDocumentTests PRIVATE
        src
        ${assimp_SOURCE_DIR}/contrib/rapidjson/include
    )
    target_compile_definitions(MyRendererSceneDocumentTests PRIVATE
        MYRENDERER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(MyRendererSceneDocumentTests PRIVATE glm::glm glad_gl_core_33)
    if(MSVC)
        target_compile_options(MyRendererSceneDocumentTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererSceneDocumentTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME scene-document-repeat-load COMMAND MyRendererSceneDocumentTests)
    add_executable(IrisLightEntityTests tests/LightEntityTests.cpp
        src/scene/Scene.cpp src/scene/SceneDocument.cpp)
    target_include_directories(IrisLightEntityTests PRIVATE src ${assimp_SOURCE_DIR}/contrib/rapidjson/include)
    target_link_libraries(IrisLightEntityTests PRIVATE glm::glm glad_gl_core_33)
    if(MSVC)
        target_compile_options(IrisLightEntityTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(IrisLightEntityTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME scene-light-entities COMMAND IrisLightEntityTests)

    add_executable(MyRendererPathTracingTests tests/PathTracingFoundationTests.cpp)
    target_link_libraries(MyRendererPathTracingTests PRIVATE MyRendererPathTracing)
    if(MSVC)
        target_compile_options(MyRendererPathTracingTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererPathTracingTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    iris_add_test(NAME path-tracing-foundation COMMAND MyRendererPathTracingTests)
    add_executable(MyRendererProgressiveTests tests/ProgressiveRenderingTests.cpp)
    target_link_libraries(MyRendererProgressiveTests PRIVATE MyRendererPathTracing)
    target_include_directories(MyRendererProgressiveTests PRIVATE ${assimp_SOURCE_DIR}/contrib/stb)
    iris_add_test(NAME path-tracing-progressive COMMAND MyRendererProgressiveTests)
    set_tests_properties(path-tracing-progressive PROPERTIES TIMEOUT 30)
    add_executable(MyRendererCpuPreviewTests tests/CpuProgressivePreviewTests.cpp)
    target_link_libraries(MyRendererCpuPreviewTests PRIVATE MyRendererPathTracing)
    target_include_directories(MyRendererCpuPreviewTests PRIVATE ${assimp_SOURCE_DIR}/contrib/stb)
    iris_add_test(NAME cpu-progressive-preview COMMAND MyRendererCpuPreviewTests)
    set_tests_properties(cpu-progressive-preview PROPERTIES TIMEOUT 30)
    add_executable(MyRendererDenoisingTests tests/DenoisingTests.cpp)
    target_link_libraries(MyRendererDenoisingTests PRIVATE MyRendererPathTracing)
    iris_add_test(NAME path-tracing-denoising COMMAND MyRendererDenoisingTests)
    set_tests_properties(path-tracing-denoising PROPERTIES TIMEOUT 30)
    add_custom_target(path-tracing-regression
        COMMAND MyRendererProgressiveTests
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/baselines/reference-images/sr-p1g-volume-glass
            ${CMAKE_CURRENT_BINARY_DIR}/path-tracing-acceptance/volume-glass
        DEPENDS path-tracing-acceptance MyRendererProgressiveTests
        COMMENT "Comparing Beauty and seven AOV HDR/PNG outputs against the fixed SAH volume-glass baseline"
    )

    add_executable(MyRendererShaderHotReloadTests
        tests/ShaderHotReloadTests.cpp
        src/render/Shader.cpp
    )
    target_include_directories(MyRendererShaderHotReloadTests PRIVATE src)
    target_link_libraries(MyRendererShaderHotReloadTests PRIVATE glad_gl_core_33 glfw glm::glm)
    if(MSVC)
        target_compile_options(MyRendererShaderHotReloadTests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererShaderHotReloadTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_custom_target(shader-hot-reload-smoke
        COMMAND $<TARGET_FILE:MyRendererShaderHotReloadTests>
        DEPENDS MyRendererShaderHotReloadTests
        COMMENT "Verifying fail-safe Shader hot reload with a real OpenGL context"
    )

    add_executable(MyRendererImageComparison tests/ImageComparison.cpp)
    target_include_directories(MyRendererImageComparison PRIVATE
        ${assimp_SOURCE_DIR}/contrib/zlib
        ${assimp_BINARY_DIR}/contrib/zlib
    )
    target_link_libraries(MyRendererImageComparison PRIVATE zlibstatic)

    if(MSVC)
        target_compile_options(MyRendererImageComparison PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(MyRendererImageComparison PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_custom_target(shadow-cascade-acceptance
        COMMAND ${CMAKE_COMMAND}
            -DRENDERER=$<TARGET_FILE:MyRenderer>
            -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
            -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/shadow-cascade-acceptance
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/ShadowCascadeAcceptance.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Checking CSM splits in Forward/Deferred and recording shadow GPU costs"
    )

    add_custom_target(glass2c-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/glass2c-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/Glass2cVisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing and comparing the Glass-2C visual regression matrix"
    )

    add_custom_target(glass2c-benchmark
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/glass2c-benchmarks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/Glass2cBenchmark.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Benchmarking Glass-2C at 1920x1080 with 1x/4x MSAA"
    )

    add_custom_target(glass4-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/glass4-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/Glass4VisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing and comparing the Glass-4 portfolio regression matrix"
    )

    add_custom_target(glass4-benchmark
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/glass4-benchmarks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/Glass4Benchmark.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Benchmarking Glass-4 per-pass GPU time at 1920x1080 and 4x MSAA"
    )

    add_custom_target(deferred-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/deferred-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/DeferredVisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing and comparing the GP-P1 Forward/Deferred regression matrix"
    )

    add_custom_target(deferred-benchmark
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/deferred-benchmarks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/DeferredBenchmark.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Benchmarking GP-P1 Forward/Deferred at 1080p with 1x/4x MSAA"
    )

    add_custom_target(local-lights-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/local-lights-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/LocalLightsVisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing and comparing the GP-P1B local-light stress matrix"
    )

    add_custom_target(local-lights-benchmark
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/local-lights-benchmarks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/LocalLightsBenchmark.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Benchmarking Forward/Deferred with 8, 32, and 64 local lights"
    )

    add_custom_target(instance-stress-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/instance-stress-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/InstanceStressVisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing and comparing the GP-P1C instance/culling/LOD scene"
    )

    add_custom_target(instance-stress-benchmark
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/instance-stress-benchmarks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/InstanceStressBenchmark.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Benchmarking GP-P1C baseline, instancing, culling, and LOD stages"
    )

    add_custom_target(screen-space-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/screen-space-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/ScreenSpaceVisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing and comparing GP-P1D SSAO/TAA static and motion views"
    )

    add_custom_target(screen-space-benchmark
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/screen-space-benchmarks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/ScreenSpaceBenchmark.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Benchmarking GP-P1D SSAO and static/moving TAA"
    )

    add_custom_target(skinning-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/skinning-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/SkinningVisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing and comparing GP-P1E bind, animated, joint, and weight views"
    )

    add_custom_target(skinning-benchmark
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/skinning-benchmarks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/SkinningBenchmark.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Benchmarking GP-P1E bind pose, GPU skinning, and debug output"
    )

    add_custom_target(foundation-visual-regression
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/foundation-visual-current
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/FoundationVisualRegression.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Capturing SR-P0 scene entities and dynamic motion vectors"
    )

    add_custom_target(renderer-regression-suite
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DCOMPARATOR=$<TARGET_FILE:MyRendererImageComparison>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/RendererRegressionSuite.cmake
        DEPENDS MyRenderer MyRendererImageComparison
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Running the complete deterministic renderer visual regression suite"
    )

    add_custom_target(renderer-benchmark-suite
        COMMAND ${CMAKE_COMMAND}
                -DRENDERER=$<TARGET_FILE:MyRenderer>
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/RendererBenchmarkSuite.cmake
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Running the complete renderer benchmark suite"
    )

    add_custom_target(gpu-transform-acceptance
        COMMAND ${CMAKE_COMMAND} -E env MYRENDERER_SMOKE_TEST=1 IRIS_TRANSFORM_TEST=1
            MYRENDERER_EDITOR_WINDOW_WIDTH=1100 MYRENDERER_EDITOR_WINDOW_HEIGHT=680
            $<TARGET_FILE:MyRenderer> ${CMAKE_CURRENT_SOURCE_DIR}/assets/models/cube.obj
        DEPENDS MyRenderer
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Checking viewport transform shortcuts, center/axis drags, rings and cancellation"
    )
endif()
