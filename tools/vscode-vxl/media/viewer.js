'use strict';
(function () {
    const vscode = acquireVsCodeApi();
    // Seen from above, the front (negative Z) and starboard.
    const DEFAULT_VIEW = { yaw: 2.5, pitch: 0.52, zoom: 1 };
    const TOP_VIEW = { yaw: 0, pitch: Math.PI / 2, zoom: 1 };
    const state = Object.assign({ functional: false, layer: null }, DEFAULT_VIEW, vscode.getState());

    function element(tag, properties, ...children) {
        const node = Object.assign(document.createElement(tag), properties);
        node.append(...children);
        return node;
    }

    const canvas = element('canvas', { tabIndex: 0 });
    canvas.setAttribute('role', 'img');
    const functionalButton = element('button', { textContent: 'Functional colors', title: 'Color voxels by their role (F)' });
    const topButton = element('button', { textContent: 'Top view', title: 'Look down with the nose up (V)' });
    const resetButton = element('button', { textContent: 'Reset view', title: 'Restore the default view (R)' });
    const slider = element('input', { type: 'range', min: 1, step: 1 });
    const sliderValue = element('output');
    const bar = element('div', { className: 'bar', hidden: true }, functionalButton, topButton, resetButton,
        element('label', { title: 'Hide the layers above to look inside' }, 'Layers', slider, sliderValue));
    const info = element('div', { className: 'info', hidden: true });
    const message = element('div', { className: 'message', textContent: 'Loading model…' });
    message.setAttribute('role', 'status');
    document.body.append(canvas, bar, info, message);

    const gl = canvas.getContext('webgl2', { antialias: true, alpha: true });
    let model = null, center = [0, 0, 0], radius = 1, vertexCount = 0, program, locations, buffers, scheduled = false;

    function showError(text) {
        model = null;
        bar.hidden = info.hidden = true;
        message.textContent = text;
        message.hidden = false;
        draw();
    }

    function setupGl() {
        const compile = (type, source) => {
            const shader = gl.createShader(type);
            gl.shaderSource(shader, source);
            gl.compileShader(shader);
            gl.attachShader(program, shader);
        };
        program = gl.createProgram();
        compile(gl.VERTEX_SHADER, `#version 300 es
            in vec3 position; in vec3 normal; in vec3 color;
            uniform vec3 center, right, up, towards; uniform vec2 scale; uniform float radius;
            out vec3 shade;
            void main() {
                vec3 p = position - center;
                gl_Position = vec4(dot(p, right) * scale.x, dot(p, up) * scale.y, -dot(p, towards) / radius * 0.9, 1.0);
                float light = 0.45 + 0.55 * max(dot(normal, normalize(towards + 0.8 * up - 0.35 * right)), 0.0);
                shade = color * light;
            }`);
        compile(gl.FRAGMENT_SHADER, `#version 300 es
            precision mediump float;
            in vec3 shade; out vec4 result;
            void main() { result = vec4(shade, 1.0); }`);
        gl.linkProgram(program);
        if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
        gl.useProgram(program);
        locations = {};
        for (const name of ['center', 'right', 'up', 'towards', 'scale', 'radius']) locations[name] = gl.getUniformLocation(program, name);
        buffers = {};
        for (const [name, type, normalized] of [['position', gl.FLOAT, false], ['normal', gl.BYTE, false], ['color', gl.UNSIGNED_BYTE, true]]) {
            buffers[name] = gl.createBuffer();
            gl.bindBuffer(gl.ARRAY_BUFFER, buffers[name]);
            const location = gl.getAttribLocation(program, name);
            gl.enableVertexAttribArray(location);
            gl.vertexAttribPointer(location, 3, type, normalized, 0, 0);
        }
        gl.enable(gl.DEPTH_TEST);
        gl.clearColor(0, 0, 0, 0);
    }

    function rebuild() {
        if (!model) return;
        const top = state.layer === null ? model.height : state.layer;
        const mesh = Vxl.mesh(model, state.functional, top - 1);
        vertexCount = mesh.count;
        for (const [name, data] of [['position', mesh.positions], ['normal', mesh.normals], ['color', mesh.colors]]) {
            gl.bindBuffer(gl.ARRAY_BUFFER, buffers[name]);
            gl.bufferData(gl.ARRAY_BUFFER, data, gl.STATIC_DRAW);
        }
        functionalButton.setAttribute('aria-pressed', state.functional);
        slider.max = model.height;
        slider.value = top;
        sliderValue.textContent = `${top}/${model.height}`;
        draw();
    }

    function draw() {
        if (scheduled) return;
        scheduled = true;
        requestAnimationFrame(() => {
            scheduled = false;
            if (!gl || gl.isContextLost()) return;
            const ratio = window.devicePixelRatio || 1;
            const width = Math.max(1, Math.round(canvas.clientWidth * ratio)), height = Math.max(1, Math.round(canvas.clientHeight * ratio));
            if (canvas.width !== width || canvas.height !== height) Object.assign(canvas, { width, height });
            gl.viewport(0, 0, width, height);
            gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
            if (!model) return;
            const { yaw, pitch } = state;
            const towards = [Math.cos(pitch) * Math.sin(yaw), Math.sin(pitch), Math.cos(pitch) * Math.cos(yaw)];
            const right = [Math.cos(yaw), 0, -Math.sin(yaw)];
            const up = [-Math.sin(pitch) * Math.sin(yaw), Math.cos(pitch), -Math.sin(pitch) * Math.cos(yaw)];
            const scale = state.zoom * 0.9 * Math.min(width, height) / radius;
            gl.uniform3fv(locations.center, center);
            gl.uniform3fv(locations.right, right);
            gl.uniform3fv(locations.up, up);
            gl.uniform3fv(locations.towards, towards);
            gl.uniform2f(locations.scale, scale / width, scale / height);
            gl.uniform1f(locations.radius, radius);
            gl.drawArrays(gl.TRIANGLES, 0, vertexCount);
        });
    }

    function describe() {
        const counts = new Map();
        for (const voxel of model.voxels) counts.set(voxel.type, (counts.get(voxel.type) || 0) + 1);
        const table = element('table');
        for (const role of Vxl.ROLES) {
            if (!counts.has(role.type)) continue;
            const swatch = element('span', { className: 'swatch' });
            swatch.style.backgroundColor = `#${role.color.toString(16).padStart(6, '0')}`;
            table.append(element('tr', {}, element('td', {}, swatch, role.name),
                element('td', { textContent: counts.get(role.type).toLocaleString() })));
        }
        const size = `${model.width} × ${model.height} × ${model.depth}`;
        const total = `${model.voxels.length.toLocaleString()} voxels`;
        info.replaceChildren(element('div', { textContent: `${size}, ${total}`, title: 'Width × height × depth' }), table);
        canvas.setAttribute('aria-label', `Voxel model, ${size}, ${total}`);
    }

    function load(bytes) {
        const next = Vxl.parse(bytes);
        if (!next.voxels.length) throw new Error('The model has no voxels.');
        model = next;
        const { low, high } = Vxl.bounds(model.voxels);
        center = low.map((value, i) => (value + high[i]) / 2);
        radius = Math.hypot(...low.map((value, i) => high[i] - value + 1)) / 2;
        if (state.layer !== null && state.layer >= model.height) state.layer = null;
        message.hidden = true;
        bar.hidden = info.hidden = false;
        describe();
        rebuild();
    }

    function update(changes, remesh) {
        Object.assign(state, changes);
        state.pitch = Math.min(Math.PI / 2, Math.max(-Math.PI / 2, state.pitch));
        state.zoom = Math.min(20, Math.max(0.25, state.zoom));
        vscode.setState(state);
        if (remesh) rebuild(); else draw();
    }

    const toggleFunctional = () => update({ functional: !state.functional }, true);
    const actions = {
        f: toggleFunctional,
        v: () => update(TOP_VIEW),
        r: () => update({ ...DEFAULT_VIEW, layer: null }, true),
        arrowleft: () => update({ yaw: state.yaw + 0.1 }),
        arrowright: () => update({ yaw: state.yaw - 0.1 }),
        arrowup: () => update({ pitch: state.pitch - 0.1 }),
        arrowdown: () => update({ pitch: state.pitch + 0.1 }),
        '+': () => update({ zoom: state.zoom * 1.15 }),
        '-': () => update({ zoom: state.zoom / 1.15 })
    };
    functionalButton.addEventListener('click', actions.f);
    topButton.addEventListener('click', actions.v);
    resetButton.addEventListener('click', actions.r);
    slider.addEventListener('input', () => {
        const layer = Number(slider.value);
        update({ layer: layer >= model.height ? null : layer }, true);
    });
    window.addEventListener('keydown', event => {
        if (!model || event.ctrlKey || event.metaKey || event.altKey) return;
        const key = event.key.toLowerCase();
        if (event.target === slider && key.startsWith('arrow')) return;
        const action = actions[key];
        if (!action) return;
        event.preventDefault();
        action();
    });
    canvas.addEventListener('pointerdown', event => canvas.setPointerCapture(event.pointerId));
    canvas.addEventListener('pointermove', event => {
        if (!event.buttons) return;
        update({ yaw: state.yaw - event.movementX * 0.01, pitch: state.pitch + event.movementY * 0.01 });
    });
    canvas.addEventListener('wheel', event => {
        event.preventDefault();
        update({ zoom: state.zoom * Math.exp(-event.deltaY * 0.001) });
    }, { passive: false });
    canvas.addEventListener('webglcontextlost', event => event.preventDefault());
    canvas.addEventListener('webglcontextrestored', () => { setupGl(); rebuild(); });
    new ResizeObserver(draw).observe(canvas);

    window.addEventListener('message', event => {
        if (event.data.type === 'error') showError(`Could not read the file. ${event.data.message}`);
        if (event.data.type !== 'model') return;
        try {
            load(new Uint8Array(event.data.data));
        } catch (error) {
            showError(`Could not show this model. ${error.message}`);
        }
    });

    if (!gl) {
        showError('This viewer needs WebGL 2, which is not available. Check that hardware acceleration is enabled in VS Code.');
        return;
    }
    setupGl();
    vscode.postMessage({ type: 'ready' });
})();
