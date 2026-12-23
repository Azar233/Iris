# Iris

<p align="center">
  <img src="assets/icons/iris-source.png" width="160" alt="Iris 鸢尾花图标">
</p>

<p align="center">
  基于 C++17 的实时三维渲染器与交互式场景编辑器。
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-17-3277AE?style=flat-square" alt="C++17">
  <img src="https://img.shields.io/badge/OpenGL-3.3-568B42?style=flat-square" alt="OpenGL 3.3">
  <img src="https://img.shields.io/badge/Vulkan-1.3-B84C60?style=flat-square" alt="Vulkan 1.3">
  <img src="https://img.shields.io/badge/platform-Windows_x64-555555?style=flat-square" alt="Windows x64">
</p>

<p align="center">
  <a href="#编辑器工作区">编辑器工作区</a> · <a href="#渲染效果">渲染效果</a> · <a href="#项目架构">项目架构</a> · <a href="#渲染管线">渲染管线</a> · <a href="#功能实现">功能实现</a> · <a href="#构建与运行">构建与运行</a>
</p>

## 编辑器工作区

![Iris 视口中的移动工具和左下角方向标](assets/readme/iris-viewport-transform.png)

选中物体后，**W** 移动、**E** 旋转、**R** 缩放。拖动中心可自由移动或等比缩放。按 Esc 取消拖动，按住鼠标右键配合 WASD 移动相机。

[构建与运行](#构建与运行) · [示例场景](#示例场景) · [项目架构](#项目架构)

## 构建与运行

Windows x64，Visual Studio 2022 的 C++ 桌面开发工具、Windows SDK、CMake 3.20+、Python 3 和 Git LFS。首次配置会下载依赖。在仓库根目录执行以下命令。

```powershell
git lfs pull
python -m pip install "Jinja2>=2.7,<4.0"
cmake --preset msvc
cmake --build --preset msvc --target MyRenderer MyRendererBatch --parallel 6
.\build-ci-msvc\Release\Iris.exe
```

入口为 [main.cpp](src/main.cpp)。右键环绕，中键平移，滚轮缩放。选择物体后可通过 [视口手柄](src/app/TransformGizmo.cpp) 或右侧属性面板修改变换，两者共用 [编辑命令](src/app/EditorCommands.cpp)。旧场景的坐标轴开关控制左下角方向标。

## 示例场景

解压后在 Iris.exe 所在目录运行。源码构建可在仓库根目录把 `.\Iris.exe` 换成 `.\build-ci-msvc\Release\Iris.exe`。每次打开一个场景，演示完关闭窗口再运行下一条。

| 场景 | 操作 | 值得观察的细节 |
|---|---|---|
| 1 · Studio | 选中 Blue Cube，依次按 W、E、R，拖动中心、彩色圆环和方块 | 右侧属性与视口同步，拖动途中按 Esc 还原。保存副本再打开检查层级 |
| 2 · 混合延迟 | 切换前向与延迟，查看缓冲面板的深度、法线、SSAO 和运动矢量 | 在球与地面接触处观察遮蔽。移动物体时看运动矢量和 TAA 历史变化 |
| 3 · 重复几何 | 观察 16 个共享球体的尺寸与颜色，缩放相机查看 LOD | 同一网格仍会因颜色和 LOD 分批。性能实验使用独立的 2500 球压力预设 |
| 4 · 体积玻璃 | 在 Raster 和 CPU Path Traced 之间切换。观察棋盘折射和玻璃吸收，查看 Direct / Indirect | CPU 渐进预览有采样噪声，移动相机会重新采样。实时近似和光路积分的结果会不同 |
| 5 · 三路径对照 | 在同一机位切换 Raster、CPU Path Traced、Vulkan Raster 和 GPU Path Traced | 观察灯光、轮廓与噪声。移动方块后检查采样重新开始。GPU PT 需要支持硬件光追的设备和驱动 |

```powershell
.\Iris.exe assets/examples/Studio/Studio.irisproject
.\Iris.exe assets/scenes/fixtures/03_deferred_ssao_taa.myscene
.\Iris.exe assets/scenes/fixtures/08_instancing_lod.myscene
.\Iris.exe assets/scenes/fixtures/12_reference_pathtracer_volume.myscene
.\Iris.exe assets/scenes/fixtures/40_gpu_path_traced.myscene
```

在解压后的程序目录执行以下命令。源码构建请将两个程序的路径改为 `.\build-ci-msvc\Release\` 下的对应文件。以下命令使用独立输出路径，重复运行请更换目录。前两条只需 CPU，后三条分别使用 Vulkan 光栅、Ray Query 和硬件路径追踪。

```powershell
.\IrisBatch.exe render-sequence assets/renderjobs/01_cpu_reference.renderjob --output "out/cpu/frame_{frame:04}"
.\IrisBatch.exe render-sequence assets/renderjobs/02_cpu_openexr.renderjob --output "out/exr/frame_{frame:04}"
.\Iris.exe raster-sequence assets/renderjobs/17_vulkan_baseline.renderjob --output "out/raster/frame_{frame:04}"
.\Iris.exe raster-sequence assets/renderjobs/19_ray_query_shadows.renderjob --output "out/ray/frame_{frame:04}"
.\IrisBatch.exe render-sequence assets/renderjobs/21_gpu_path_traced.renderjob --output "out/gpu/frame_{frame:04}"
```

显卡不支持光追时可继续展示前四个场景与 CPU 参考图。发布包保留示例需要的 Stanford 网格及许可，Sponza 压力资产和已停用模块的反例仅留在源码仓库。

## 渲染效果

以下图像由 IrisBatch 使用 CPU 路径追踪生成。[示例场景](assets/examples/Optics)

### Stanford Bunny 与 Dragon

| 不透明材质 · 256 SPP | 吸收玻璃 · 折射率 1.52 · 256 SPP |
| --- | --- |
| ![不透明的兔子与龙](assets/readme/optics/opaque.png) | ![透过玻璃观察棋盘格折射](assets/readme/optics/glass.png) |

### Cornell Box

| 直接光 | 间接光 | 完整光照 |
| --- | --- | --- |
| ![直接光与遮挡](assets/readme/optics/direct.png) | ![红绿墙面的间接反射](assets/readme/optics/indirect.png) | ![区域光下的双盒场景](assets/readme/optics/cornell.png) |

### PBR 材质对照

横向看粗糙度，观察左上方灯板的倒影如何变宽。纵向看金属度，观察高光从接近白色变为铜色。

| 金属度 / 粗糙度 | 0.12 | 0.36 | 0.68 |
| --- | --- | --- | --- |
| **0 · 非金属** | ![非金属，粗糙度 0.12](assets/readme/optics/sphere-ceramic1.png) | ![非金属，粗糙度 0.36](assets/readme/optics/sphere-ceramic2.png) | ![非金属，粗糙度 0.68](assets/readme/optics/sphere-ceramic3.png) |
| **1 · 金属** | ![金属，粗糙度 0.12](assets/readme/optics/sphere-copper1.png) | ![金属，粗糙度 0.36](assets/readme/optics/sphere-copper2.png) | ![金属，粗糙度 0.68](assets/readme/optics/sphere-copper3.png) |

每格单独渲染，基色、机位和灯光固定。使用各向同性 GGX，512 SPP。[材质场景与任务文件](assets/examples/Optics)

### Spot Cow

<p align="center">
  <img src="assets/readme/optics/cow.png" width="360" alt="Spot Cow 的纹理映射与接触阴影">
</p>

## 项目架构

[共享设置](src/render/RendererSettings.h)与只读模型数据连接三条路径。[OpenGL 帧流程](src/render/Renderer.cpp)按通道组织，[CPU 路径追踪](src/pathtracer/ProgressiveRenderer.cpp)负责参考图与渐进采样，[Vulkan 资源管理](src/vulkan/VulkanResources.cpp)服务光栅与硬件光追。当前维护 Windows x64 / MSVC。

[编辑器](src/app)和[批处理程序](src/runtime)共用[场景](src/scene)、[相机](src/render/Camera.h)、[模型数据](src/asset)和渲染任务。编辑器负责交互预览，IrisBatch 按任务文件中的相机、采样参数与帧范围输出图像。

## 实例化对照

在 RTX 4060 Laptop GPU 上，OpenGL 前向渲染 2500 个球体，1280×720、4× MSAA，关闭视锥剔除与 LOD。两组每帧绘制 80 万个三角形。按网格与颜色分批后，绘制调用从 **2501 次降到 7 次**。静止机位 CPU 帧时间 P95 从 **6.79 ms 降到 3.69 ms**，GPU P50 分别为 2.04 和 2.07 ms。每组预热 60 帧、测量 300 帧，取三轮中位数。隐藏窗口，关闭垂直同步。

在仓库根目录执行 `python tools/MeasureInstancing.py` 可复现静止和环绕两种机位的对照。[测量脚本](tools/MeasureInstancing.py) · [分批实现](src/render/OpenGlOpaque.cpp)

## 渲染管线

| 渲染路径 | 主要流程 |
| --- | --- |
| [OpenGL 光栅化](src/render/Renderer.cpp) | 前向或混合延迟渲染 → PBR 光照与阴影 → HDR 合成与色调映射 |
| [CPU 路径追踪](src/pathtracer/ProgressiveRenderer.cpp) | 相机射线 → BVH 求交 → 光源与 BSDF 多重重要性采样 → 逐像素渐进累积 |
| [Vulkan](src/vulkan) | 光栅化可通过 Ray Query 计算方向光阴影，GPU 路径追踪使用硬件光追管线。 |

## 功能实现

- **场景编辑**支持 OBJ、glTF 和 DAE 导入，可调整父子层级、局部变换、材质和灯光。
- **光照与材质**支持基于图像的照明、金属与粗糙度工作流、玻璃折射和体吸收。
- **渲染输出**支持单帧与序列渲染，可分别导出深度、法线、直接光和间接光等通道。

## 许可与致谢

Iris 源于西安交通大学图形学课程框架 [Dandelion](https://github.com/XJTU-Graphics/dandelion)。项目代码采用 [MIT 许可](LICENSE)。

<details>
<summary>第三方依赖、模型来源与使用许可</summary>

### Third-party notices

The optional `IRIS_ENABLE_VULKAN` diagnostic uses Khronos Vulkan-Headers
v1.3.290 (Apache-2.0 OR MIT, with per-file exceptions recorded upstream):
https://github.com/KhronosGroup/Vulkan-Headers/tree/v1.3.290.
The archive is pinned by SHA256
`918a8bb31b8312fd649fd1d1826443da870f33f3187c16c4528aa94927409bab`.
Enabled Runtime installations include `licenses/Vulkan-Headers-LICENSE.md`
and the full license texts under `licenses/Vulkan-Headers/`. GLFW dynamically
loads the operating system's Vulkan loader; no loader or GPU driver is bundled.
The developer-only smoke executable writes PNGs using GLFW's bundled
`stb_image_write.h` (public domain / MIT); it is not installed in Runtime.

Iris fetches the following pinned dependencies while configuring. Their
canonical license files are copied into the `licenses` directory of release
packages; those licenses apply to the dependency code and take precedence over
this summary.

| Component | Pinned version | License | Upstream |
| --- | --- | --- | --- |
| GLFW | 3.4 | zlib/libpng | <https://github.com/glfw/glfw> |
| GLM | 1.0.3 | MIT or Happy Bunny (Modified MIT) | <https://github.com/g-truc/glm> |
| glad | 2.0.8 | Apache-2.0 / CC0 (component-dependent) | <https://github.com/Dav1dde/glad> |
| tinyobjloader | 1.0.6 | MIT | <https://github.com/tinyobjloader/tinyobjloader> |
| TinyEXR | 1.0.13 | BSD-3-Clause | <https://github.com/syoyo/tinyexr> |
| Dear ImGui | 1.92.7-docking | MIT | <https://github.com/ocornut/imgui> |
| Assimp | 6.0.5 | BSD-3-Clause; bundled components retain their own notices | <https://github.com/assimp/assimp> |

Assimp brings the stb image loader, RapidJSON and zlib into this build. Their
license notices remain in the fetched Assimp source tree and Assimp's canonical
license file is shipped with packaged binaries.

MSVC-built Windows packages also include the compiler-provided release CRT
redistributable DLLs discovered by CMake's `InstallRequiredSystemLibraries`.
These Microsoft runtime components are not covered by the project's MIT license.
Windows system libraries and the OpenGL driver are supplied by the operating
system and GPU installation, rather than copied from the development machine.

### Asset licenses and provenance

### Source assets and runtime redistribution

| Asset group | Provenance | License |
| --- | --- | --- |
| `assets/environments/kloofendal_48d_partly_cloudy_puresky_4k.exr` | Poly Haven, “Kloofendal 48d Partly Cloudy (Pure Sky)” (Greg Zaal and Jarod Guest) | CC0 1.0 |
| `cube.obj`, `sphere.obj`, material/glass/prism/skinning regression fixtures and their textures | Created or procedurally generated for Iris | MIT, under the project license |
| `assets/examples/Studio/` | Iris Studio sample using cube, sphere and ordinary materials | MIT, under the project license |
| `assets/icons/iris-source.png`, `iris-icon.png`, `iris.ico` | AI-generated iris artwork, revised and selected for Iris | Distributed under the project MIT license |
| `assets/icons/editor-atlas.png` | Lucide editor icons and the [Tabler filled folder](https://github.com/tabler/tabler-icons/blob/v3.46.0/icons/filled/folder.svg), rasterized from the adjacent vendored sources | Lucide ISC and Tabler MIT. The original notices are in `assets/icons/lucide/LICENSE` and `assets/icons/tabler/LICENSE`. |
| `assets/readme/*.png` | Captured from the Iris editor; the studio scene uses the CC0 Poly Haven models listed below | MIT, under the project license |
| `assets/models/polyhaven/*` | Five 1K glTF showcase models from Poly Haven; see credits below | CC0 1.0 |
| `assets/benchmarks/m3c/sponza/*` | Intel Sponza 2022 by Frank Meinl, sponsored by Anton Kaplanyan; derived opaque glTF with 512 px textures; full source credit and license adjacent | CC BY 4.0, with the source's additional notice |
| `assets/benchmarks/m3c/stanford/*` | Stanford Bunny and classic Cyberware Dragon, Stanford Computer Graphics Laboratory; repaired closed geometry for glass tests; provenance and changes adjacent | Research use and free redistribution with acknowledgement; commercial use or products for sale require Stanford permission |

### Source-tree-only reference models

`assets/benchmarks/khronos-sponza/` contains the unmodified Khronos
glTF-Sample-Assets Crytek Sponza model for local evaluation, including its
cloth and alpha-masked foliage. Upstream revision and per-file hashes are
recorded in `SOURCE.json`; the original `LICENSE.md`, metadata and CRYENGINE
license reference are adjacent. Model assets are covered by the upstream
CRYENGINE Limited License Agreement, not Iris MIT or the Intel Sponza CC BY
license. This directory, including its Iris scene, is excluded from CPack
runtime installation; redistribution permission has not been established by
this integration.

The following legacy/reference models remain useful for local importer checks,
but are deliberately excluded from CPack binary releases:

- `bunny.obj` and `bunny_hole.dae`: Stanford Bunny derivatives. Stanford permits
  research use and free redistribution with acknowledgement, but restricts
  commercial product use without permission. Source: Stanford Computer Graphics
  Laboratory, Stanford 3D Scanning Repository.
- `dragon2.dae`: Stanford Dragon derivative. The same Stanford repository terms
  apply.
- `cow.dae`, `spot_*.obj` / `spot_*.mtl`, and their `spot_*` / `hmap.jpg`
  textures: legacy sample assets whose exact
  upstream revision and redistribution grant have not yet been established.

No rights beyond the original owners' terms are claimed for these reference
models. Do not include them in a commercial or redistributable build until their
provenance is replaced with a verifiable permissive source.

The original procedural room (`src/pathtracer/AcceptanceScene.cpp`),
`emissive_test.*` fixtures, and the retained regression resources in
`tests/baselines/` were created for Iris and are covered by the project MIT license.

### Poly Haven credits

| Local directory | Asset | Author(s) | Source | Approx. triangles |
| --- | --- | --- | --- | ---: |
| `ArmChair_01` | Arm Chair 01 | Kirill Sannikov | <https://polyhaven.com/a/ArmChair_01> | 6K |
| `modern_coffee_table_01` | Modern Coffee Table 01 | Amin | <https://polyhaven.com/a/modern_coffee_table_01> | 5K |
| `ceramic_vase_01` | Ceramic Vase 01 | James Ray Cock | <https://polyhaven.com/a/ceramic_vase_01> | 3K |
| `anthurium_botany_01` | Anthurium Botany 01 | Rico Cilliers, Rob Tuytel | <https://polyhaven.com/a/anthurium_botany_01> | 4K |
| `bronze_whale_statue` | Bronze Whale Statue | Tina | <https://polyhaven.com/a/bronze_whale_statue> | 4K |

### Environment assets

#### `kloofendal_48d_partly_cloudy_puresky_4k.exr`

- Asset: [Kloofendal 48d Partly Cloudy (Pure Sky)](https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky)
- Authors: Greg Zaal (original capture), Jarod Guest (pure-sky edit)
- Source: Poly Haven, 4K OpenEXR download
- License: [CC0 1.0](https://polyhaven.com/license)
- Source MD5: `2deea8da39fc5c379984d7887044575d`
- Source SHA-256: `c63773fc7392f0fcac48edc48e1fd72afd79b1e1033c9618c7b0dc3f19313a16`

The HDRI is redistributed unchanged. Poly Haven does not require attribution
for CC0 assets; the source is retained here for provenance and reproducibility.

#### `overcast_soil_puresky_2k.exr`

- Asset: [Overcast Soil (Pure Sky)](https://polyhaven.com/a/overcast_soil_puresky)
- Authors: Sergej Majboroda (original), Jarod Guest (sky edit)
- Source: Poly Haven, 2K OpenEXR download
- License: [CC0 1.0](https://polyhaven.com/license)
- Source MD5: `e3889939fbd1f73f125647219667b9e8`
- Size: `18,347,191` bytes

This optional sky-only HDRI is used by the open-ocean Hero. The partly-cloudy
asset remains the default for scenes that do not specify `environmentPreset`.

#### `kloofendal_43d_clear_puresky_2k.exr`

- Asset: [Kloofendal 43d Clear (Pure Sky)](https://polyhaven.com/a/kloofendal_43d_clear_puresky)
- Author: Greg Zaal
- Source: Poly Haven, 2K OpenEXR download
- License: [CC0 1.0](https://polyhaven.com/license)
- Source MD5: `b3ef8fd516ada04254d9927cee7032da`
- Size: `18,420,718` bytes

The clear midday sky is `environmentPreset=2`; the Inspector can switch between
clear, overcast, and partly-cloudy skies without changing the scene's wave settings.

</details>
