# MapWeaver

**Turn scattered map services into one coherent map.**

English · [简体中文](README.zh-CN.md)

![License](https://img.shields.io/badge/license-MIT-2ea44f)
![C++](https://img.shields.io/badge/C%2B%2B-14-00599C)
![Qt](https://img.shields.io/badge/Qt-6.12-41CD52)
![CMake](https://img.shields.io/badge/CMake-3.28%2B-064F8C)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%28pending%29-9aa0a6)
![Status](https://img.shields.io/badge/status-0.1.0%20pre--release-f97316)

MapWeaver is a cross-platform desktop map client **and** a reusable C++14 core library. It connects to WMS, WMTS, XYZ and ArcGIS REST services, stacks them on one canvas, reprojects them into a coordinate system of your choosing, and keeps telling you the truth about what it actually rendered.

It is not a demo: the official workbench and the embeddable SDK run through the same map pipeline, the same budget ledger and the same cancellation semantics.

---

## Why MapWeaver

**A render either exists or it does not.** MapWeaver distinguishes `Complete`, `Partial`, `Empty`, `Failed` and `Canceled` results instead of collapsing them into "no image". A layer that fails during a refresh never inherits the previous frame. A partially successful view reports which sources actually contributed. A service that answers `HTTP 200` with a zero-byte body is reported as an empty response — not as a transparent map, and not as a successful blank page.

**Every approximation is labelled.** When a reprojection cannot be proven exact, the frame says so, and an unknown accuracy stays unknown instead of being printed as `0 m`. Falling back from a preferred operation to another available one is flagged on the layer. The Ballpark path is a display decision, never a silent substitute for a real one.

**The core is genuinely standalone.** `MapWeaver::Core` is C++14, links no Qt, exposes only standard-library types in its public headers, and is verified from a *relocated* install by a consumer that never sees Qt, Catch2 or Python. If you already have a renderer, you can keep it and use MapWeaver only for service handling, CRS and pixels.

**Four protocols, one canvas.** WMS 1.1.1/1.3.0, WMTS 1.0.0 (KVP and REST), XYZ (global presets and arbitrary regional grids) and ArcGIS REST (MapServer/ImageServer, cached and dynamic) can be ordered, hidden, pan/zoomed, reprojected and refreshed together — over any 2D CRS you can describe.

**Evidence, not adjectives.** Claims in these documents are tagged by evidence layer: source inspection, controlled build, automated test, instrumented run, native window, platform acceptance. A passing build is not reported as a passing product.

---

## What works today

Everything below is implemented **and** backed by controlled tests on **Windows 11 x64 / MSVC 2022 / Release**. Boundaries matter as much as features, so each row states its limit.

| Area | Implemented and verified | Boundary |
| --- | --- | --- |
| **WMS** | 1.1.1 and 1.3.0 discovery, GetMap, GetFeatureInfo, explicit time/elevation/vendor dimensions, adjustable server-side drawing DPI, vendor image formats (PNG8, GeoServer PNG/JPEG mixes) | Axis order decided by the actual response, not by a version switch |
| **WMTS** | 1.0.0 KVP and REST tile bindings, matrix sets with origin/axis/limits, dimensions, in-tile identify, multiple REST templates per format | One-format sampling; not every industry tile profile |
| **XYZ** | Global Web Mercator preset, explicit regional grids (source CRS, origin, per-level matrix size), `{-y}` bottom-up numbering, fractional service pixel ratios (1.5×, 1.1×), visible-attribution merging | No server-side attribute query by design |
| **ArcGIS REST** | Catalog/folder/direct `MapServer`/`ImageServer`, cached tiles, dynamic export, both Identify flavours, single explicit UTC instant, ImageServer JPEG quality, signed image references with explicit cross-origin grants, Server/Portal token issuance and federation | Resource categories beyond map/imagery are a long-term goal, not this release |
| **Imagery** | PNG/APNG (IDAT default image), JPEG, WebP (first complete canvas for animated files), GIF, BMP, TIFF/GeoTIFF service rasters, embedded ICC (relative colorimetric), Exif orientation recorded without rotating the service grid | Common SDR profiles only — no HDR, CMYK/YCCK, or arbitrary ICC |
| **CRS** | Arbitrary 2D definitions (WKT1/WKT2/PROJJSON/Esri/authority ids), original axis order and units preserved, canvas CRS picker, named custom CRS library, exact direct pass-through, client-side warp through a controlled PROJ/GDAL kernel | No geometric approximators; missing grids or epochs are reported, not invented |
| **Reprojection policy** | `Strict` remains the SDK default; the desktop uses `BestAvailable`, labels approximate results and never silently upgrades precision | 3D/time-varying operations are design-level, not rendered |
| **Authentication** | Bearer, API key (header or query), HTTP Basic with realm-scoped challenge, ArcGIS token issuance/Portal federation, OAuth 2.0 authorization code + PKCE through the system browser, DPAPI-protected storage on Windows | Secrets default to session-only; no plaintext fallback |
| **Networking** | Static curl/OpenSSL with a pinned CA bundle, strict chain/host verification, HTTP↔HTTPS compatibility for declared operation addresses, system/HTTP/SOCKS5 proxy with live switch-over | Hardening is not a product goal; compatibility with imperfect real services is |
| **Desktop** | QGIS-style icon toolbars, dockable browser and layer panels, drag ordering with insertion lines, view history, pointer-anchored zoom, four identify modes, layer info, layout persistence, proxy settings | The workbench is a product, not a validation harness |
| **Runtime** | Async tasks with deadlines, one safe automatic retry, bounded queues, live resource accounting, frozen frames readable after close, per-frame generation identity | Budgets are measured on real allocations; no RSS guarantee |

---

## Architecture

```mermaid
flowchart TB
    UI["Official workbench<br/>C++17 · Qt 6 Widgets"]
    SDK["Your application<br/>C++14 · no Qt"]
    subgraph CORE["MapWeaver::Core — C++14, no Qt, standard-library types"]
        RT["Runtime / MapSession<br/>tasks · budgets · cancellation · close"]
        SRC["Sources<br/>WMS · WMTS · XYZ · ArcGIS REST"]
        NET["HTTP / TLS / proxy<br/>connection-scoped identity"]
        IMG["Image pipeline<br/>decode · ICC · composite"]
        CRS["CRS engine<br/>exact pass-through + warp"]
        FRAME["Scene to frame<br/>Complete · Partial · Empty · Failed"]
    end
    subgraph EXT["Pinned third-party, private symbols"]
        PROJ["PROJ 9.9 + pinned proj.db"]
        GDAL["GDAL 3.13 warp / GTiff kernel"]
        TLS["curl 8.23 + OpenSSL 3.5 + CA"]
        CODECS["libpng · libjpeg-turbo · libwebp · Wuffs · LCMS · Expat"]
    end
    UI --> RT
    SDK --> RT
    RT --> SRC
    SRC --> NET
    SRC --> IMG
    IMG --> FRAME
    CRS --> FRAME
    FRAME --> UI
    FRAME --> SDK
    NET --> TLS
    CRS --> PROJ
    CRS --> GDAL
    IMG --> CODECS
```

The core owns the whole business pipeline. The GUI owns only adaptation: dialogs, models, painting, and the decision of what to show while a new frame is still in flight.

---

## Getting started

### Use the desktop application

Build and install the `Application` component, run `bin/MapWeaver` (or `MapWeaver.exe` on Windows), click the empty canvas, enter a service URL, and double-click a layer. Connection settings, proxy settings and the custom CRS library are stored as separate files next to your configuration; the `.layout.json` panel layout never stores maps, layers or view history.

A full walkthrough — token-protected services, ArcGIS OAuth, XYZ regional grids, WMTS templates, identify modes, canvas CRS — is in [docs/USER_GUIDE.md](docs/USER_GUIDE.md) (Chinese).

### Embed the core

```cmake
find_package(MapWeaver CONFIG REQUIRED)
target_link_libraries(your_app PRIVATE MapWeaver::Core)
```

```cpp
#include <mapweaver/Runtime.h>
#include <mapweaver/FrameSnapshot.h>

// An explicit, absolute resource directory — the core never guesses a PROJ database.
mapweaver::RuntimeOptions options;
options.resourceLocations.resourceDirectory = resourceDirectory;
const auto runtime = mapweaver::Runtime::Create(options);
const auto session = (*runtime.GetValue())->CreateMapSession();

// Discovery is an asynchronous task; keep the capability snapshot it produces.
mapweaver::WmsConnectionSpec connection;
connection.url = "https://example.org/geoserver/wms";
const auto discovery = (*session.GetValue())->DiscoverWms(connection);

// … poll TaskHandle::GetOutcome(), then take the WmsSourceSnapshot from the outcome.

mapweaver::WmsLayerSelection selection;
selection.source = wmsSource;              // the snapshot, not a display name
selection.layerId = chosenLayerId;
selection.format = "image/png";
selection.crsIdentifier = "EPSG:3857";
const auto layer = (*runtime.GetValue())->CreateLayerSource(selection);

// The view target CRS and each source request CRS stay independent.
mapweaver::SceneSpec scene;
scene.view.crs = (*layer.GetValue())->GetCrs();
scene.view.grid.numColumns = 1024;
scene.view.grid.numRows = 768;
scene.view.grid.transform = {minX, stepX, 0.0, maxY, 0.0, stepY};
scene.layers.push_back({*layer.GetValue(), true});   // bottom to top
const auto applied = (*session.GetValue())->ApplyScene(scene);

// … wait for the task, then read FrameMetadata (generation, completeness) and the pixels.
```

This skeleton is abridged: error handling, task waiting, partial-frame handling and asynchronous close are omitted. Complete, compiling programs are in [examples/wms_view](examples/wms_view/main.cpp) and [examples/arcgis_view](examples/arcgis_view/main.cpp); the integration guide is [docs/SDK.md](docs/SDK.md).

### Build from source

> **MapWeaver does not download dependencies behind your back.** The ordinary build consumes an explicitly prepared prefix and never borrows a system GIS install. `dependencies/Prepare.cmake` fetches, patches and builds every pinned source into that prefix, verifying SHA-256 identity at each step. The first preparation is a long build — that is the design, not a bug.

```powershell
# Windows, from the repository root, inside a native x64 MSVC developer prompt.
$productPrefix = Join-Path $PWD '.local/deps/full-release'
$common = @('-DMAPWEAVER_CONFIGURATION=Release', "-DMAPWEAVER_DEPENDENCY_INSTALL_PREFIX=$productPrefix")

# Prepare each group into the same prefix; network/pixels/warp may need explicit Perl, nm and NASM.
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=crs     -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=network -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=wms     -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=pixels  -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=warp    -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=gtiff   -P dependencies/Prepare.cmake
cmake @common -DMAPWEAVER_DEPENDENCY_GROUP=gui     -P dependencies/Prepare.cmake

# Build and install the desktop application (C++17 + dynamic Qt 6).
cmake -S . -B build/gui-release -G Ninja -DCMAKE_BUILD_TYPE=Release `
      "-DMAPWEAVER_DEPENDENCY_PREFIX=$productPrefix" -DMAPWEAVER_BUILD_GUI=ON
cmake --build build/gui-release
cmake --install build/gui-release --prefix out/application-release --component Application
```

Requirements, the Linux path, the test dependency groups and every validation entry point are in [docs/BUILDING.md](docs/BUILDING.md). Core-only builds skip the `gui` group and do not look for Qt at all.

---

## Maturity and boundaries

| | State |
| --- | --- |
| **Windows 11 x64 / MSVC 2022 / Release** | Accepted for the four raster protocols and the desktop workbench. The latest full controlled suite reports **529/529 passing**, including a relocated C++14 SDK consumer; the native desktop flows carry their own separately instrumented evidence. See [docs/STATUS.md](docs/STATUS.md) for the exact candidate, timings and evidence layers. |
| **Linux / Ubuntu 24.04 / GCC 13** | Build entries and portable code paths exist; **not yet accepted**. Do not assume parity. |
| **Prebuilt binaries** | None. Source build only — no packaged installer, no signing pipeline. |
| **Coverage claim** | Exactly the matrix above. Not "all WMS services", not every image variant, not every CRS or projection grid, not every device DPI. |

The project is at `0.1.0` and pre-release. Treat it as a serious engineering base with a deliberately narrow, documented claim surface.

---

## Documentation

Project documentation is written in Chinese; the two READMEs are the bilingual entry points.

| Document | Contents |
| --- | --- |
| [docs/USER_GUIDE.md](docs/USER_GUIDE.md) | Using the desktop app: connections, layers, identify, CRS, proxies, build and install |
| [docs/SDK.md](docs/SDK.md) | C++ integration: sources, frames, reprojection policies, authentication, close semantics |
| [docs/BUILDING.md](docs/BUILDING.md) | Explicit dependency preparation, build, install, tests and validation entry points |
| [docs/PROJECT_CHARTER.md](docs/PROJECT_CHARTER.md) | Vision, product shape, first-release scope, hard constraints, non-goals |
| [docs/REQUIREMENTS.md](docs/REQUIREMENTS.md) | The B01–B20 baseline with confirmation, implementation and acceptance state |
| [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) | C++ style, Chinese Doxygen headers, testing evidence layers, commit privacy rules |
| [docs/ROADMAP.md](docs/ROADMAP.md) | Phases, deliverables and the conditions for moving on |
| [docs/STATUS.md](docs/STATUS.md) | **The single source of truth** for the current phase, task and next steps |
| [docs/RESEARCH.md](docs/RESEARCH.md) | Sources, versions, evidence boundaries and outstanding research |
| [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) | Every third-party dependency actually shipped, with licenses and delivery boundaries |
| [AGENTS.md](AGENTS.md) | The unified entry rules all AI coding tools must read before working here |

---

## How this project is developed

MapWeaver is **owner-directed**. The owner defines requirements, makes the trade-offs and approves designs; implementation is largely produced by AI coding tools working against the same repository rules, design documents and evidence standards. This is deliberate, and it shapes how contributions work:

- Design comes before code. Features arrive with a written design, an execution plan and verifiable acceptance conditions.
- Evidence is layered. A build passing, a test passing, a program running, and a platform combination being accepted are four different claims.
- Documents are maintained in place, not appended to. Git carries the history.

See [CONTRIBUTING.md](CONTRIBUTING.md) for the workflow, the commit rules and the privacy constraints. Security reports go to [SECURITY.md](SECURITY.md). The community standard is in [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).

---

## License

MapWeaver's own code is released under the [MIT License](LICENSE). This does **not** cover third-party libraries or map data:

- Qt 6 is used by the desktop application only, dynamically linked under LGPLv3.
- PROJ, SQLite, curl, OpenSSL, zlib, Expat, libpng, libjpeg-turbo, libwebp, Wuffs, Little CMS and a pinned GDAL kernel keep their own licenses and notices.
- The desktop application and the SDK each install their own license and attribution material.

Read [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) before redistributing anything. Map service data carries its own provider terms — fetching a layer in MapWeaver grants you no rights over that data.
