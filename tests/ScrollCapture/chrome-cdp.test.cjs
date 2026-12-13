const { test } = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')

function setup() {
    const callbacks = {}
    const event = name => ({ addListener(fn) { callbacks[name] = fn } })
    const messages = []
    const calls = []
    const port = {
        postMessage: msg => messages.push(msg), disconnect() {},
        onDisconnect: event('disconnect'), onMessage: event('message')
    }
    const tab = { id: 42, windowId: 1, active: true, url: 'https://example.org/' }
    const root = { width: 960, viewportWidth: 960, height: 2056, top: 123, view: 633, dpr: 2 }
    const frame = { frameId: 0, documentId: 'a', result: root }
    const debuggerApi = {
        onDetach: event('detach'),
        attach: async () => calls.push('attach'),
        detach: async () => calls.push('detach'),
        sendCommand: async (target, cmd, params) => {
            calls.push(cmd)
            assert.equal(target.tabId, tab.id)
            if (cmd === 'Page.getLayoutMetrics')
                return { cssContentSize: { x: 0, y: 0, width: 960, height: 2056 } }
            assert.equal(cmd, 'Page.captureScreenshot')
            assert.equal(params.captureBeyondViewport, true)
            assert.equal(params.clip.y, 0)
            return { data: 'cG5n' }
        }
    }
    const chrome = {
        debugger: debuggerApi, runtime: { connectNative: () => port },
        action: { onClicked: event('click'), setBadgeText: async () => {} },
        scripting: { executeScript: async () => [structuredClone(frame)] },
        tabs: { get: async () => tab, onActivated: event('switch'),
                onUpdated: event('update'), onRemoved: event('remove') }
    }
    const ctx = vm.createContext({ chrome, performance, importScripts() {}, clearTimeout() {},
        setTimeout: (cb, ms) => { if (ms < 1000) cb() } })
    for (const file of ['tiles.js', 'worker.js'])
        vm.runInContext(fs.readFileSync(path.resolve(__dirname, '../../tools/scroll-probe/chrome-cdp', file), 'utf8'), ctx)
    return { ctx, tab, root, frame, messages, calls, callbacks, debuggerApi }
}

test('existing tab, no attach before native handshake, no scroll, detach after delivery', async () => {
    const { tab, calls, callbacks, messages } = setup()
    callbacks.click(tab)
    assert.equal(calls.length, 0)
    await callbacks.message({ request: 'measure' })
    assert.equal(messages.at(-1).top, 123)
    assert.equal(calls.filter(c => c === 'Page.captureScreenshot').length, 2)
    await callbacks.message({ request: 'chunk' })
    assert.equal(messages.at(-1).chunk, 'cG5n')
    await callbacks.message({ request: 'commit' })
    assert.equal(messages.at(-1).ready, true)
    await callbacks.message({ saved: true })
    assert.equal(calls.at(-1), 'detach')
})

test('recheck the document and viewport before commit', async () => {
    for (const fault of ['replacement', 'scroll', 'hidden', 'focus']) {
        const { tab, frame, root, callbacks, messages } = setup()
        callbacks.click(tab)
        await callbacks.message({ request: 'measure' })
        await callbacks.message({ request: 'chunk' })
        if (fault === 'replacement') frame.documentId = 'b'
        if (fault === 'scroll') root.top++
        if (fault === 'hidden') tab.active = false
        if (fault === 'focus') root.error = 'viewport'
        await callbacks.message({ request: 'commit' })
        assert.ok(messages.at(-1).error)
        assert.equal(messages.at(-1).ready, undefined)
    }
})

test('unstable pixels block transfer even if dimensions agree', async () => {
    const { tab, callbacks, debuggerApi, messages } = setup()
    const send = debuggerApi.sendCommand
    let i = 0
    debuggerApi.sendCommand = (...args) => args[1] === 'Page.captureScreenshot'
        ? { data: String(++i) } : send(...args)
    callbacks.click(tab)
    await callbacks.message({ request: 'measure' })
    assert.equal(messages.at(-1).error, 'raster_changed')
})

test('cancel during debugger attachment detaches without taking any snapshot', async () => {
    const { tab, callbacks, calls, debuggerApi } = setup()
    let finish
    debuggerApi.attach = () => new Promise(resolve => { finish = resolve })
    callbacks.click(tab)
    const response = callbacks.message({ request: 'measure' })
    await new Promise(resolve => setImmediate(resolve))
    const closed = callbacks.click(tab)
    finish()
    await Promise.all([response, closed])
    assert.deepEqual(calls, ['detach'])
})

test('tiles cover the last row with exact majority overlap and distinct evidence', () => {
    const { ctx } = setup()
    const origins = ctx.tileOrigins(24512)
    assert.equal(origins.length, 16)
    assert.equal(origins[0], 0)
    assert.equal(origins.at(-1) + 3072, 24512)
    assert.ok(origins.every((y, i) => i === 0 || (y - origins[i - 1] > 0 && y - origins[i - 1] < 1536)))
    const rows = Uint32Array.from({ length: 1600 }, (_, i) => i)
    const copy = rows.slice()
    ctx.verifyOverlap(rows, copy, 1)
    copy[1599]++
    assert.throws(() => ctx.verifyOverlap(rows, copy, 1), /tile_disagrees/)
    assert.throws(() => ctx.verifyOverlap(rows.fill(0), rows, 1), /weak_overlap/)
    assert.throws(() => ctx.verifyOverlap(rows, rows, 2), /short_overlap/)
})
