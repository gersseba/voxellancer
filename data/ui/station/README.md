# Station backgrounds

Voxel-style scene illustrations (688x384) generated with PixelLab, reused by
Conquest's station tabs: armory, market, bar and hangar. Style: chunky voxel
blocks, isometric view, dark navy/teal metal, cyan glow lights, amber accents,
no text or characters. New scenes should match the existing set.

The PNG files are the source artwork. Runtime uses DXT1 DDS files made with
`python3 tools/pngtodds.py <name>.png <name>.dds` (macOS, uses `sips`).
Per-scene cropping is set in `conquest::ConquestStation::background()`.
