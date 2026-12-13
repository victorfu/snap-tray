const { test } = require('node:test')
const assert = require('node:assert/strict')
const vm = require('node:vm')
const fs = require('node:fs')
const path = require('node:path')

function setup() {
    const handlers = {}, messages = []
    const event = name => ({ addListener(fn) { handlers[name] = fn } })
    const tab = { id: 3, active: true, windowId: 4, url: 'https://example.org/' }
    const root = { scrollHeight: 1000, scrollWidth: 400, scrollTop: 0 }
    const port = { onMessage: event('message'), onDisconnect: event('lost'),
        postMessage: message => messages.push(message), disconnect() {} }
    const chrome = {
        runtime: { connectNative: () => port },
        action: { onClicked: event('click'), setBadgeText: async () => {} },
        tabs: { get: async () => tab, onActivated: event('switch'),
            onUpdated: event('update'), onRemoved: event('remove') }
    }
    const ctx = vm.createContext({ chrome, clearTimeout() {}, setTimeout() {},
        innerWidth: 400, innerHeight: 200, devicePixelRatio: 2,
        visualViewport: { pageLeft: 0, pageTop: 0, scale: 1, width: 400, height: 200 },
        document: { scrollingElement: root, hasFocus: () => true, visibilityState: 'visible',
            readyState: 'complete', fonts: { status: 'loaded' }, images: [] },
        window: { scrollTo({ top }) { root.scrollTop = top } } })
    vm.runInContext(fs.readFileSync(path.resolve(__dirname,
        '../../tools/scroll-probe/chrome-viewport/worker.js'), 'utf8'), ctx)
    return { ctx, handlers, messages, tab, root }
}

test('position plan keeps majority overlap through the terminal input', () => {
    const { ctx } = setup()
    const g = ctx.sample(null, null)
    const positions = ctx.plan(g)
    assert.equal(positions.at(-1), 800)
    assert.ok(positions.every((v, i) => i === 0 || v - positions[i - 1] < 100))
    assert.throws(() => ctx.plan({ ...g, top: 1 }), /unsupported_root/)
    assert.throws(() => ctx.plan({ ...g, height: 6000 }), /budget/)
})

test('check for user movement, nested-only roots and invalid steps before input', () => {
    const { ctx, root } = setup()
    const before = ctx.sample(null, null)
    for (const y of [-1, 0, 100]) assert.equal(ctx.sample(before, y).error, 'bad_step')
    assert.equal(root.scrollTop, 0)
    ctx.sample(before, 90)
    assert.equal(root.scrollTop, 90)
    ctx.visualViewport.pageTop = 90
    assert.equal(ctx.sample(before, 180).error, 'geometry_changed')
    assert.equal(root.scrollTop, 90)
    assert.throws(() => ctx.plan({ ...before, height: 200 }), /unsupported_root/)
})

test('exact seam rejects one altered pixel, weak texture and ambiguous repeats', () => {
    const { ctx } = setup()
    const rows = Uint32Array.from({ length: 128 }, (_, i) => i)
    const shifted = rows.map(v => v + 32)
    ctx.verify(rows, shifted, 1, 32)
    shifted[95]++
    assert.throws(() => ctx.verify(rows, shifted, 1, 32), /overlap_changed/)
    assert.throws(() => ctx.verify(rows, rows, 1, 64), /short_overlap/)
    const repeated = rows.map(v => v % 16)
    assert.throws(() => ctx.verify(repeated, repeated, 1, 32), /ambiguous_overlap/)
    assert.throws(() => ctx.verify(rows.fill(0), rows, 1, 32), /weak_overlap/)
})

test('a second click or tab change invalidates the session before scrolling', () => {
    for (const cancel of ['click', 'switch']) {
        const { ctx, handlers, tab, messages } = setup()
        handlers.click(tab)
        const session = vm.runInContext('current', ctx)
        assert.equal(messages[0].start, 'viewport')
        handlers[cancel](cancel === 'switch' ? { tabId: 5 } : tab)
        assert.throws(() => ctx.guard(session), /cancelled/)
    }
})

test('the last jump asks the browser for its actual bottom, including fractions', () => {
    const { ctx, root } = setup()
    root.scrollTop = ctx.visualViewport.pageTop = 720
    ctx.window.scrollTo = ({ top }) => {
        root.scrollTop = ctx.visualViewport.pageTop = Math.min(top, 800.5)
    }
    const before = ctx.sample(null, null)
    ctx.sample(before, 800)
    assert.equal(root.scrollTop, 800.5)
    assert.equal(ctx.sample({ ...before, top: 800 }, null).error, 'geometry_changed')
})
