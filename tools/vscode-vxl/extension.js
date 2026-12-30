'use strict';
const crypto = require('crypto');
const vscode = require('vscode');

const VIEW_TYPE = 'voxellancer.vxl';

function html(webview, media) {
    const nonce = crypto.randomBytes(16).toString('hex');
    const uri = name => webview.asWebviewUri(vscode.Uri.joinPath(media, name));
    return `<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${webview.cspSource}; script-src 'nonce-${nonce}';">
<link rel="stylesheet" href="${uri('viewer.css')}">
<title>VXL Viewer</title>
</head>
<body>
<script nonce="${nonce}" src="${uri('vxl.js')}"></script>
<script nonce="${nonce}" src="${uri('viewer.js')}"></script>
</body>
</html>`;
}

class VxlEditorProvider {
    constructor(context) {
        this.media = vscode.Uri.joinPath(context.extensionUri, 'media');
    }

    openCustomDocument(uri) {
        return { uri, dispose() {} };
    }

    resolveCustomEditor(document, panel) {
        const { webview } = panel;
        const send = async () => {
            try {
                const data = await vscode.workspace.fs.readFile(document.uri);
                await webview.postMessage({ type: 'model', data: new Uint8Array(data) });
            } catch (error) {
                await webview.postMessage({ type: 'error', message: error.message });
            }
        };
        const folder = vscode.Uri.joinPath(document.uri, '..');
        const watcher = vscode.workspace.createFileSystemWatcher(new vscode.RelativePattern(folder, '*.vxl'));
        const refresh = uri => { if (uri.toString() === document.uri.toString()) send(); };
        const subscriptions = [
            watcher, watcher.onDidChange(refresh), watcher.onDidCreate(refresh),
            // The page asks for the model whenever it (re)loads, e.g. after its tab was hidden.
            webview.onDidReceiveMessage(message => { if (message.type === 'ready') send(); })
        ];
        panel.onDidDispose(() => subscriptions.forEach(item => item.dispose()));
        webview.options = { enableScripts: true, localResourceRoots: [this.media] };
        webview.html = html(webview, this.media);
    }
}

function activate(context) {
    context.subscriptions.push(vscode.window.registerCustomEditorProvider(VIEW_TYPE, new VxlEditorProvider(context)));
}

module.exports = { activate };
