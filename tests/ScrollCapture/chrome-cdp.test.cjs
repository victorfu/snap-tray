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

function lazyPage(count = 1) {
    const { ctx } = setup()
    const root = { scrollWidth: 800, scrollHeight: 3000, scrollTop: 120 }
    const images = Array.from({ length: count }, () => ({
        complete: false, naturalWidth: 0, loading: 'lazy', currentSrc: 'fixture.png',
        getAttribute(name) { return this[name] },
        setAttribute(name, value) { this[name] = value },
        async decode() {
            assert.equal(this.loading, 'eager')
            this.complete = true
            this.naturalWidth = 100
        }
    }))
    Object.assign(ctx, {
        innerWidth: 800, innerHeight: 600, devicePixelRatio: 2,
        visualViewport: { width: 800, height: 600, scale: 1, pageLeft: 0, pageTop: 120 },
        document: { scrollingElement: root, images, hasFocus: () => true,
            visibilityState: 'visible', readyState: 'complete', fonts: { status: 'loaded' },
            body: { querySelectorAll: () => [] } }
    })
    return { ctx, images, root }
}

test('preloading is opt-in and restores the original loading attribute', async () => {
    const { ctx, images } = lazyPage()
    assert.equal((await ctx.inspectRoot()).error, 'image_pending')
    assert.equal(images[0].complete, false)
    const sample = await ctx.inspectRoot(true)
    assert.equal(sample.preloaded, 1)
    assert.equal(sample.top, 120)
    assert.equal(images[0].loading, 'lazy')
    assert.equal((await ctx.inspectRoot()).preloaded, 0)
})

test('image failure, layout drift and a superseding page edit fail safely', async () => {
    for (const fault of ['broken', 'moved', 'replaced']) {
        const { ctx, images, root } = lazyPage()
        images[0].decode = async function () {
            if (fault === 'broken') throw Error('failed')
            if (fault === 'moved') root.scrollHeight++
            if (fault === 'replaced') this.loading = 'auto'
        }
        assert.equal((await ctx.inspectRoot(true)).error,
            fault === 'moved' ? 'preload_reflow' : 'image_pending')
        assert.equal(images[0].loading, fault === 'replaced' ? 'auto' : 'lazy')
    }
    const { ctx, images } = lazyPage(33)
    assert.equal((await ctx.inspectRoot(true)).error, 'image_pending')
    assert.ok(images.every(image => !image.complete && image.loading === 'lazy'))
})

test('anchored layers and inner panes remain visible in the diagnostics', async () => {
    const { ctx } = lazyPage(0)
    ctx.document.body.querySelectorAll = () => ['fixed', 'sticky', 'static'].map(position =>
        ({ position, visibility: 'visible', getClientRects: () => [{}],
            overflowY: position === 'static' ? 'auto' : 'visible', scrollHeight: 100, clientHeight: 60 }))
    ctx.getComputedStyle = node => node
    const { fixed, sticky, panes } = await ctx.inspectRoot()
    assert.deepEqual([fixed, sticky, panes], [1, 1, 1])
})
