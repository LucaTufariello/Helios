# Changelog

## Marine SAR output — 26 November 2026

- Terrain correction no longer applies SNAP's sea no-data option
  (`nodataValueAtSea=false`). It was masking every pixel at sea level, which
  removed the ocean as well as every vessel, wake and offshore structure in it:
  a real GRD product came back 97.5% transparent, with valid data only on land.
  The sea now keeps its own low backscatter values.
- The bounded display preview now multi-looks each geographic cell (the cell
  mean) instead of sampling one pixel or taking the cell maximum. A mean keeps
  water at its own grey level; a per-cell maximum lifts the sea floor by the
  brightest speckle sample in each cell (6–7 dB over ~64 samples) and paints a
  light-grey mottled ocean that hides the chosen contrast. A cell containing a
  pixel that saturates the display window keeps its full brightness, so a vessel
  or corner reflector covering one or two source pixels still appears as a white
  pixel in the preview of a 340 km swath. Each cell covers exactly its share of
  the source grid, so the preview stays geographically aligned with the overlay
  bounds even when the reduction ratio is not an integer.
- Documented the behaviour and the marine workflow limits: VV for hulls, measure
  on the scientific GeoTIFF, and treat a single pass as a candidate, not a
  confirmed vessel.
- Added a **fixed display window** (`displayMinDb`/`displayMaxDb`, single
  polarization) to Raw GRD processing. The automatic percentile stretch fills the
  full display ramp with the scene's own range, so a water-dominated product
  renders as mid-grey water; a fixed window keeps the sea dark and lets a hull
  saturate to white. The window is validated in the worker and recorded in the
  result metadata.

## Hosted vision analysis — 26 November 2026

- Added **View → Cloud vision analysis…**, which sends one linked optical display
  preview and a plain-language target ("ships", "radars", "antennas", "trenches")
  to a Mistral vision model and shows the written answer plus any localized boxes.
- The Mistral API key is stored only in the operating-system credential store
  under the `mistral` account, with explicit save and forget actions and no
  plaintext fallback. Uploads happen only on an explicit **Analyze preview**.
- The request is bounded: the preview is downscaled to 1568 pixels and re-encoded
  as JPEG, the body and response are size-capped, redirects and cookies are
  refused, and the key is never placed in a URL, log or error message.
- Accepted detections are recorded as ordinary unreviewed observations with a new
  `mistral-vision` provenance branch: request, source-preview and provider-response
  SHA256 hashes, normalized and pixel image boxes, and geographic bounds inside the
  evidence footprint. The existing ONNX provenance rules are unchanged.
- Answers without the requested JSON boxes are still shown; a malformed response
  never discards the text. Observations are rejected unless the source product,
  preview hash and evidence link still match.
- Added core and window regression suites, shared optical-evidence selection and
  proposal verification between local and hosted assistance, and the
  [cloud vision guide](docs/MISTRAL-VISION.md).

## Focused display and source set — 19 November 2026

- Removed the map display filters (monochrome, thermal and night vision). The
  globe now always renders the standard imagery path; the shader, layer panel,
  workspace links and validation checks no longer carry display styles.
- Reduced the Sky section to Military Flights (adsb.lol) and Space Missions
  (Launch Library 2). Atmosphere, Satellites and Live Flights were removed with
  their network, parser, history and workspace plumbing, and the bundled SGP4/SDP4
  propagation library, its license notice and reference vectors are gone.
- Submarine cable routes now reach the map in full: a dedicated batched line-list
  layer draws all bundled TeleGeography geometries in one GPU mesh, landing points
  get their own marker budget, and reference geometry no longer competes with live
  trail budgets. The status line reports rendered cable route points.
- Removed Road Traffic Flow (TomTom) from the Ground section with its feed
  descriptor, tile cache, parser, credential field and tests; the shared map no
  longer carries relative flow layers.
- Removed the car/foot/bike directions tool (public OSRM) with its routing
  request, route/step parser, management UI tab, map layer and tests. Place
  lookup (Photon), annotations and workspace links remain unchanged.
- Updated the maintained documentation and tests to the reduced 15-source set.

## C++/Qt-only application — 19 November 2026

- Removed the Swift macOS client, its SwiftPM packages, Metal engine wrapper and
  Swift build scripts. The C++20/Qt 6 desktop client is now the only application.
- Moved the retained C++/Python/data payload into platform-neutral locations:
  `native/sgp4/`, `native/workers/`, `native/resources/` and
  `native/desktop/Tests/Fixtures/`.
- Updated CMake, Linux packaging, CI and the Makefile to the new layout; replaced
  the Swift CI job with scientific-worker tests.
- Adopted clang-format for hand-written C++ and added the application icon to the
  macOS bundle.
- Fixed macOS packaging for Homebrew Qt 6.11: quarantine storage is probed on the
  download directory itself, since the sealed system volume reports `/` as
  read-only, and the notice collector now ignores a library's own install name and
  records SPDX licence identifiers when a formula ships no licence text.
- Preserved mission, product and workspace document compatibility; the Qt suites
  own the former cross-client fixtures.
- The fallback globe is drawn as a depth-free background layer, so coarse imagery
  no longer shows dark seams where the globe's own tessellation dips close to the
  imagery surface at long camera ranges.
- The desktop application is named Helios: the macOS bundle and executable are
  `Helios.app` and `bin/Helios`, with matching menu-bar, Dock, Linux desktop-entry
  and CI artifact names.

## Native application — 12 October 2026

- Retired the browser application, Node services, web assets, Vite/npm dependencies,
  Pinokio launchers, browser QA scripts, caches and obsolete website documentation.
- Made native bundled reference datasets and the transit registry canonical.
- Added direct `make` build/test/format commands and Apple Silicon macOS CI.
- Replaced migration/parity UI with the native About panel and current capability
  documentation. Preserved native data compatibility, licensing and source notices.
- Native map workspace and Mission Control use clearer navigation, a searchable
  imagery library, acquisition thumbnails, review/task summaries and adaptive
  light/dark surfaces.
- Optical retrieval retains bounded retries, diagnostics and cancellation cleanup
  for slow or interrupted archive reads.

Earlier implementation history remains in Git. The maintained source, testing and
installation documentation describes the native macOS application.
