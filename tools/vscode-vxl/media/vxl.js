'use strict';
// .vxl decoding and meshing without any VS Code or DOM dependency, so Node can test it.
// The format is defined by tools/ship-designs.py (encode_vxl) and src/resource/clusterloader.cpp.
(function (root) {
    // Type ids, legacy color prefixes and functional colors of data/voxels.ini.
    const ROLES = [
        { type: 0, name: 'Hull', color: 0xD8DCE0 },
        { type: 1, name: 'Armor', prefix: 0x000A, color: 0x667788 },
        { type: 2, name: 'Shield generator', prefix: 0x000B, color: 0xCC66FF },
        { type: 3, name: 'Cockpit', prefix: 0x000C, color: 0x00FF00 },
        { type: 4, name: 'Weapon mount', prefix: 0x000D, color: 0xFFFF00 },
        { type: 5, name: 'Engine slot', prefix: 0x000E, color: 0x0000FF },
        { type: 6, name: 'Fuel', prefix: 0x000F, color: 0xFF0000 },
        { type: 7, name: 'Energy generator', prefix: 0x0010, color: 0xFF9900 },
        { type: 8, name: 'Crucial', prefix: 0xC00C, color: 0x00FFFF },
        { type: 9, name: 'Cargo', prefix: 0x0011, color: 0xC8A050 }
    ];
    const BY_PREFIX = new Map(ROLES.filter(role => role.prefix).map(role => [role.prefix, role]));
    const MAX_VOXELS = 4000000;

    function decodeCell(code, typed) {
        if (typed) {
            const type = code >>> 28;
            if (!ROLES[type]) throw new Error(`Unknown voxel type ${type}.`);
            return { type, group: code >>> 24 & 15, color: code & 0xFFFFFF };
        }
        const color = code & 0xFFFFFF;
        const role = BY_PREFIX.get(color >>> 8);
        return role ? { type: role.type, group: color & 255, color: role.color } : { type: 0, group: 0, color };
    }

    // Returns { width, height, depth, typed, voxels: [{ x, y, z, type, group, color }] }.
    function parse(bytes) {
        const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
        let pos = 0;
        const need = count => { if (pos + count > bytes.length) throw new Error('The file is truncated.'); };
        const u16 = () => { need(2); pos += 2; return view.getUint16(pos - 2, true); };
        const varint = () => {
            let value = 0;
            for (let shift = 0; shift < 35; shift += 7) {
                need(1);
                const byte = bytes[pos++];
                value += (byte & 127) * 2 ** shift;
                if (byte < 128) return value;
            }
            throw new Error('The file contains an invalid number.');
        };
        if (String.fromCharCode(...bytes.subarray(0, 4)) !== 'VXL1') throw new Error('This is not a VXL1 file.');
        pos = 4;
        const width = u16(), height = u16(), depth = u16();
        need(1);
        const typed = bytes[pos++] !== 0;
        const paletteSize = varint();
        need(paletteSize * 4);
        const palette = [];
        for (let i = 0; i < paletteSize; ++i, pos += 4) {
            const code = view.getUint32(pos, true);
            palette.push(code === 0 ? null : decodeCell(code, typed));
        }
        const voxels = [];
        const total = width * height * depth;
        for (let cell = 0; cell < total;) {
            const index = varint(), run = varint();
            if (index >= palette.length || run === 0 || cell + run > total) throw new Error('The voxel data is corrupt.');
            const entry = palette[index];
            if (entry) {
                if (voxels.length + run > MAX_VOXELS) throw new Error(`Models over ${MAX_VOXELS} voxels are not supported.`);
                for (let i = cell; i < cell + run; ++i) {
                    voxels.push({
                        x: i % width,
                        y: height - 1 - Math.floor(i / (width * depth)),
                        z: Math.floor(i / width) % depth,
                        type: entry.type, group: entry.group, color: entry.color
                    });
                }
            }
            cell += run;
        }
        return { width, height, depth, typed, voxels };
    }

    const FACES = [[0, -1], [0, 1], [1, -1], [1, 1], [2, -1], [2, 1]].map(([axis, side]) => {
        const [a, b] = [0, 1, 2].filter(i => i !== axis);
        const normal = [0, 0, 0];
        normal[axis] = side;
        const corners = [[-1, -1], [1, -1], [1, 1], [-1, -1], [1, 1], [-1, 1]].map(([u, v]) => {
            const corner = [0, 0, 0];
            corner[axis] = side / 2;
            corner[a] = u / 2;
            corner[b] = v / 2;
            return corner;
        });
        return { normal, corners };
    });

    // Triangles of all exposed faces of the layers up to topLayer.
    function mesh(model, functional, topLayer) {
        const { width, depth } = model;
        const key = (x, y, z) => x + width * (z + depth * y);
        const voxels = model.voxels.filter(voxel => voxel.y <= topLayer);
        const occupied = new Set(voxels.map(voxel => key(voxel.x, voxel.y, voxel.z)));
        const solid = (x, y, z) => x >= 0 && x < width && z >= 0 && z < depth && occupied.has(key(x, y, z));
        const exposed = [];
        for (const voxel of voxels) {
            for (const face of FACES) {
                const [nx, ny, nz] = face.normal;
                if (!solid(voxel.x + nx, voxel.y + ny, voxel.z + nz)) exposed.push(voxel, face);
            }
        }
        const count = exposed.length / 2 * 6;
        const positions = new Float32Array(count * 3);
        const normals = new Int8Array(count * 3);
        const colors = new Uint8Array(count * 3);
        let at = 0;
        for (let i = 0; i < exposed.length; i += 2) {
            const voxel = exposed[i], face = exposed[i + 1];
            const color = functional ? ROLES[voxel.type].color : voxel.color;
            for (const corner of face.corners) {
                positions.set([voxel.x + corner[0], voxel.y + corner[1], voxel.z + corner[2]], at);
                normals.set(face.normal, at);
                colors.set([color >> 16 & 255, color >> 8 & 255, color & 255], at);
                at += 3;
            }
        }
        return { count, positions, normals, colors };
    }

    function bounds(voxels) {
        const low = [Infinity, Infinity, Infinity], high = [-Infinity, -Infinity, -Infinity];
        for (const { x, y, z } of voxels) {
            [x, y, z].forEach((value, i) => {
                low[i] = Math.min(low[i], value);
                high[i] = Math.max(high[i], value);
            });
        }
        return { low, high };
    }

    const api = { ROLES, parse, mesh, bounds };
    if (typeof module !== 'undefined') module.exports = api;
    else root.Vxl = api;
})(this);
