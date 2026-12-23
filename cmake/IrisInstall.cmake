install(TARGETS MyRenderer MyRendererBatch RUNTIME DESTINATION . COMPONENT Runtime)
if(MSVC)
    # Ship the compiler's redistributable CRT beside the executables so the ZIP
    # does not depend on a development machine's Visual C++ installation.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT Runtime)
    include(InstallRequiredSystemLibraries)
    if(NOT CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
        message(FATAL_ERROR "MSVC redistributable runtime libraries are required for the Iris package")
    endif()
endif()
install(DIRECTORY shaders/ DESTINATION shaders COMPONENT Runtime)
install(
    DIRECTORY assets/
    DESTINATION assets
    COMPONENT Runtime
    # Source-only captures, design files and fixtures without a runtime dependency.
    PATTERN "readme" EXCLUDE
    PATTERN "*.md" EXCLUDE
    PATTERN "clouds" EXCLUDE
    PATTERN "shader-materials" EXCLUDE
    PATTERN "shader-scenes" EXCLUDE
    PATTERN "icons/iris-source.png" EXCLUDE
    PATTERN "icons/iris.ico" EXCLUDE
    PATTERN "examples/Optics/cow.*" EXCLUDE
    PATTERN "renderjobs/18_*" EXCLUDE
    PATTERN "renderjobs/20_*" EXCLUDE
    PATTERN "scenes/fixtures/39_*" EXCLUDE
    # Keep the Stanford meshes used by Optics. Sponza stress jobs stay in the source tree.
    PATTERN "benchmarks/m3c/sponza*" EXCLUDE
    PATTERN "renderjobs/22_*" EXCLUDE
    PATTERN "renderjobs/25_*" EXCLUDE
    # Local evaluation asset: preserve the upstream CRYENGINE terms; do not
    # automatically redistribute it with Iris runtime packages.
    PATTERN "benchmarks/khronos-sponza" EXCLUDE
    PATTERN "models/bunny*" EXCLUDE
    PATTERN "models/cow.dae" EXCLUDE
    PATTERN "models/dragon2.dae" EXCLUDE
    PATTERN "models/spot*" EXCLUDE
    PATTERN "models/textures/spot*" EXCLUDE
    PATTERN "models/textures/hmap.jpg" EXCLUDE
)
if(IRIS_ENABLE_VULKAN)
    install(FILES ${iris_vulkan_headers_SOURCE_DIR}/LICENSE.md DESTINATION licenses RENAME Vulkan-Headers-LICENSE.md COMPONENT Runtime)
    install(DIRECTORY ${iris_vulkan_headers_SOURCE_DIR}/LICENSES/ DESTINATION licenses/Vulkan-Headers COMPONENT Runtime)
endif()
install(FILES README.md LICENSE DESTINATION . COMPONENT Runtime)
install(FILES ${glfw_SOURCE_DIR}/LICENSE.md DESTINATION licenses RENAME GLFW-LICENSE.md COMPONENT Runtime)
install(FILES ${glm_SOURCE_DIR}/copying.txt DESTINATION licenses RENAME GLM-LICENSE.txt COMPONENT Runtime)
install(FILES ${MYRENDERER_GLAD_FETCH_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME GLAD-LICENSE.txt COMPONENT Runtime)
install(FILES ${tinyobjloader_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME TINYOBJLOADER-LICENSE.txt COMPONENT Runtime)
install(FILES ${tinyexr_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME TINYEXR-LICENSE.txt COMPONENT Runtime)
install(FILES ${imgui_SOURCE_DIR}/LICENSE.txt DESTINATION licenses RENAME IMGUI-LICENSE.txt COMPONENT Runtime)
install(FILES ${assimp_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME ASSIMP-LICENSE.txt COMPONENT Runtime)

set(CPACK_GENERATOR "ZIP")
set(CPACK_PACKAGE_NAME "Iris")
set(CPACK_PACKAGE_VENDOR "Iris contributors")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(MYRENDERER_PACKAGE_ARCH "x64")
else()
    set(MYRENDERER_PACKAGE_ARCH "x86")
endif()
set(CPACK_PACKAGE_FILE_NAME "Iris-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${MYRENDERER_PACKAGE_ARCH}")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_COMPONENTS_ALL Runtime)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
include(CPack)
