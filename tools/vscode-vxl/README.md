# Voxellancer VXL Viewer

A VS Code extension that shows `.vxl` voxel models in 3D when you open them. It
is read-only and reloads when the file changes on disk, for example after
running `tools/ship-designs.py`.

## Install

From this folder, with Node.js and CMake installed:

```sh
cmake -E make_directory ../../build
npm run package
code --install-extension ../../build/vxl-viewer.vsix
```

## Controls

| Input | Action |
|---|---|
| Drag, arrow keys | Turn the model |
| Wheel, `+` and `-` | Zoom |
| `F` | Switch between visual and functional colors |
| `V` | Top view, nose up |
| `R` | Reset the view and layers |
| Layers slider | Hide the upper layers to look inside |

## Development

Run `npm test` for the decoder tests. There are no dependencies to install. To
debug, start VS Code with `code --extensionDevelopmentPath=<this folder>`.
Decoding and meshing live in `media/vxl.js`. Keep it in step with `encode_vxl`
in `tools/ship-designs.py` and with `data/voxels.ini`.
