# Station backgrounds

Voxel-style scene illustrations (688x384) generated with PixelLab, one per
station section: overview (space station exterior), armory, market, bar and
hangar (used for the route). Style: chunky voxel blocks, isometric view, dark
navy/teal metal, cyan glow lights, amber accents, no text or characters. New
scenes should use `overview.png` as the style reference.

The PNG files are the source artwork. Runtime uses DXT1 DDS files made with
`python3 tools/pngtodds.py <name>.png <name>.dds` (macOS, uses `sips`).
Per-scene zoom focus and tint are set in `StationOutfitter::draw()`.
