#include "app/FileDialog.h"

#include <algorithm>
#include <array>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

std::optional<std::filesystem::path> openModelFileDialog(std::string& error) {
    error.clear();
#ifdef _WIN32
    std::array<wchar_t, 32768> filePath{};
    static constexpr wchar_t filter[] =
        L"3D models (*.obj;*.dae;*.gltf;*.glb)\0*.obj;*.dae;*.gltf;*.glb\0"
        L"OBJ model (*.obj)\0*.obj\0"
        L"COLLADA model (*.dae)\0*.dae\0"
        L"glTF model (*.gltf;*.glb)\0*.gltf;*.glb\0"
        L"All files (*.*)\0*.*\0\0";

    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = filePath.data();
    dialog.nMaxFile = static_cast<DWORD>(filePath.size());
    dialog.lpstrTitle = L"Open 3D model";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&dialog) != FALSE) {
        return std::filesystem::path(filePath.data());
    }

    const DWORD code = CommDlgExtendedError();
    if (code != 0U) {
        error = "The Windows file picker failed with code " + std::to_string(code);
    }
    return std::nullopt;
#else
    error = "The native model file picker is currently available on Windows only.";
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path> openSceneFileDialog(std::string& error) {
    error.clear();
#ifdef _WIN32
    std::array<wchar_t, 32768> filePath{};
    static constexpr wchar_t filter[] =
        L"Iris project or scene (*.irisproject;*.myscene;*.shaderscene)\0*.irisproject;*.myscene;*.shaderscene\0"
        L"All files (*.*)\0*.*\0\0";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = filePath.data();
    dialog.nMaxFile = static_cast<DWORD>(filePath.size());
    dialog.lpstrTitle = L"Open Iris project or scene";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&dialog) != FALSE) return std::filesystem::path(filePath.data());
    const DWORD code = CommDlgExtendedError();
    if (code != 0U) error = "The Windows file picker failed with code " + std::to_string(code);
    return std::nullopt;
#else
    error = "The native scene file picker is currently available on Windows only.";
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path> newProjectFileDialog(std::string& error) {
    error.clear();
#ifdef _WIN32
    std::array<wchar_t, 32768> filePath{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = L"Iris Project (*.irisproject)\0*.irisproject\0\0";
    dialog.lpstrFile = filePath.data();
    dialog.nMaxFile = static_cast<DWORD>(filePath.size());
    dialog.lpstrTitle = L"Choose a parent location and the name of your new project folder";
    dialog.lpstrDefExt = L"irisproject";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&dialog) != FALSE) return std::filesystem::path(filePath.data());
    const DWORD code = CommDlgExtendedError();
    if (code != 0U) error = "The Windows file picker failed with code " + std::to_string(code);
#else
    error = "The native project file picker is currently available on Windows only.";
#endif
    return std::nullopt;
}

std::optional<std::filesystem::path> openRenderJobFileDialog(std::string& error) {
    error.clear();
#ifdef _WIN32
    std::array<wchar_t, 32768> filePath{};
    static constexpr wchar_t filter[] =
        L"Iris Render Job (*.renderjob)\0*.renderjob\0"
        L"All files (*.*)\0*.*\0\0";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = filePath.data();
    dialog.nMaxFile = static_cast<DWORD>(filePath.size());
    dialog.lpstrTitle = L"Open Iris Render Job";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&dialog) != FALSE) return std::filesystem::path(filePath.data());
    const DWORD code = CommDlgExtendedError();
    if (code != 0U) error = "The Windows file picker failed with code " + std::to_string(code);
    return std::nullopt;
#else
    error = "The native Render Job file picker is currently available on Windows only.";
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path> saveSceneFileDialog(
    const std::filesystem::path& suggestedPath,
    std::string& error,
    bool createSceneFolder
) {
    error.clear();
#ifdef _WIN32
    std::array<wchar_t, 32768> filePath{};
    const std::wstring suggested = suggestedPath.wstring();
    std::copy_n(suggested.c_str(), std::min(suggested.size(), filePath.size() - 1U), filePath.data());
    static constexpr wchar_t filter[] =
        L"Iris scene (*.myscene)\0*.myscene\0"
        L"All files (*.*)\0*.*\0\0";
    static constexpr wchar_t extension[] = L"myscene";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = filePath.data();
    dialog.nMaxFile = static_cast<DWORD>(filePath.size());
    dialog.lpstrTitle = createSceneFolder ? L"Choose the name of your new Iris scene folder" : L"Save Iris scene";
    dialog.lpstrDefExt = extension;
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!createSceneFolder) dialog.Flags |= OFN_OVERWRITEPROMPT;
    if (GetSaveFileNameW(&dialog) != FALSE) return std::filesystem::path(filePath.data());
    const DWORD code = CommDlgExtendedError();
    if (code != 0U) error = "The Windows file picker failed with code " + std::to_string(code);
    return std::nullopt;
#else
    (void)suggestedPath;
    (void)createSceneFolder;
    error = "The native scene file picker is currently available on Windows only.";
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path> saveCpuRenderFileDialog(
    const std::filesystem::path& suggestedPath, std::string& error
) {
    error.clear();
#ifdef _WIN32
    std::array<wchar_t, 32768> filePath{};
    const std::wstring suggested = suggestedPath.wstring();
    std::copy_n(suggested.c_str(), std::min(suggested.size(), filePath.size() - 1U), filePath.data());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = L"PNG image (*.png)\0*.png\0\0";
    dialog.lpstrFile = filePath.data();
    dialog.nMaxFile = static_cast<DWORD>(filePath.size());
    dialog.lpstrTitle = L"Export CPU path traced image";
    dialog.lpstrDefExt = L"png";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&dialog) != FALSE) return std::filesystem::path(filePath.data());
    const DWORD code = CommDlgExtendedError();
    if (code != 0U) error = "The Windows file picker failed with code " + std::to_string(code);
    return std::nullopt;
#else
    (void)suggestedPath;
    error = "The native image file picker is currently available on Windows only.";
    return std::nullopt;
#endif
}
