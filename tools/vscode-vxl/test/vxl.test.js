'use strict';
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const Vxl = require('../media/vxl.js');

const ROOT = path.resolve(__dirname, '../../..');

function models(folder) {
    return fs.readdirSync(folder, { recursive: true }).filter(name => name.endsWith('.vxl')).map(name => path.join(folder, name));
}

// Header, palette of u32 codes and (index, run) pairs, all below 128.
function file([width, height, depth], typed, palette, runs) {
    const codes = Buffer.alloc(palette.length * 4);
    palette.forEach((code, i) => codes.writeUInt32LE(code, i * 4));
    return new Uint8Array(Buffer.concat([Buffer.from('VXL1'),
        Buffer.from([width, 0, height, 0, depth, 0, typed ? 1 : 0, palette.length]), codes, Buffer.from(runs.flat())]));
}

test('reads the same cells as the typed CSV fixture', () => {
    const folder = path.join(ROOT, 'test/loader');
    const model = Vxl.parse(fs.readFileSync(path.join(folder, 'typedtest.vxl')));
    assert.deepStrictEqual([model.width, model.height, model.depth, model.typed], [3, 1, 1, true]);
    assert.deepStrictEqual(model.voxels, [
        { x: 0, y: 0, z: 0, type: 0, group: 0, color: 0x000D33 },
        { x: 1, y: 0, z: 0, type: 4, group: 3, color: 0xAABBCC }]);
});

test('stores the top layer first, then z, then x', () => {
    const { voxels } = Vxl.parse(file([2, 2, 2], true, [0, 0x00112233], [[0, 1], [1, 1], [0, 4], [1, 1], [0, 1]]));
    assert.deepStrictEqual(voxels.map(({ x, y, z }) => [x, y, z]), [[1, 1, 0], [0, 0, 1]]);
});

test('decodes module colors of untyped files', () => {
    const { voxels } = Vxl.parse(file([1, 1, 1], false, [0, 0x000D02], [[1, 1]]));
    assert.deepStrictEqual(voxels, [{ x: 0, y: 0, z: 0, type: 4, group: 2, color: 0xFFFF00 }]);
});

test('rejects broken files', () => {
    const valid = file([2, 1, 1], true, [0, 1], [[1, 2]]);
    assert.throws(() => Vxl.parse(new Uint8Array([1, 2, 3])), /not a VXL1/);
    assert.throws(() => Vxl.parse(valid.subarray(0, valid.length - 1)), /truncated/);
    assert.throws(() => Vxl.parse(file([2, 1, 1], true, [0, 1], [[1, 3]])), /corrupt/);
    assert.throws(() => Vxl.parse(file([2, 1, 1], true, [0, 0xF0000000], [[1, 2]])), /type 15/);
});

test('meshes only exposed faces, and opens the model at a layer cut', () => {
    const cube = Vxl.parse(file([3, 3, 3], true, [0, 0x00FFFFFF], [[1, 27]]));
    assert.strictEqual(Vxl.mesh(cube, false, 2).count, 54 * 6);
    assert.strictEqual(Vxl.mesh(cube, false, 0).count, 30 * 6);
});

test('matches the roles of data/voxels.ini', () => {
    const sections = fs.readFileSync(path.join(ROOT, 'data/voxels.ini'), 'utf8').split(/^\[/m).slice(1).map(text => {
        const value = key => { const found = new RegExp(`^${key} *= *(\\S+)`, 'm').exec(text); return found ? Number(found[1]) : undefined; };
        return { type: value('type'), prefix: value('prefix'), color: value('color') };
    }).sort((a, b) => a.type - b.type);
    assert.deepStrictEqual(sections, Vxl.ROLES.map(({ type, prefix, color }) => ({ type, prefix, color })));
});

test('reads and meshes every model of the game', () => {
    const files = models(path.join(ROOT, 'data'));
    assert.ok(files.length > 50);
    for (const name of files) {
        const model = Vxl.parse(fs.readFileSync(name));
        assert.ok(Vxl.mesh(model, true, model.height).count > 0, name);
    }
});
