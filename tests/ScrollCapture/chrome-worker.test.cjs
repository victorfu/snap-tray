// node --test tests/ScrollCapture/chrome-worker.test.cjs
const { test } = require('node:test')
const assert = require('node:assert/strict')
const vm = require('node:vm')
const fs = require('node:fs')
const path = require('node:path')

function fixture() {
    const handlers = {}
    const event = name => ({ addListener: callback => { handlers[name] = callback } })
    const sent = []
    const port = {
        onDisconnect: event('lost'), onMessage: event('message'),
        postMessage: message => sent.push(message), disconnect: () => { port.closed = true }
    }
    const tab = { id: 1, active: true }
    const frame = { frameId: 0, documentId: 'first', result: { active: true, top: 0, height: 900, view: 300 } }
    const chrome = {
        tabs: {
            get: async () => tab, onActivated: event('switch'), onRemoved: event('remove'),
            onUpdated: event('update')
        },
        action: { onClicked: event('click'), setBadgeText: async () => {} },
        scripting: { executeScript: async ({ world, target }) => {
            assert.equal(world, 'ISOLATED')
            assert.equal(target.tabId, tab.id)
            if (target.documentIds) assert.equal(target.documentIds[0], 'first')
            return [frame]
        } },
        runtime: { connectNative: () => port }
    }
    const worker = path.resolve(__dirname, '../../tools/scroll-probe/chrome/worker.js')
    vm.runInNewContext(fs.readFileSync(worker, 'utf8'), { chrome, importScripts() {}, geometry() {} })
    return { handlers, sent, port, tab, frame }
}

test('binds a request to the original document, stops on replacement', async () => {
    const { handlers, tab, sent, frame, port } = fixture()
    await handlers.click(tab)
    assert.equal(sent[0].start, true)
    frame.result.top = 128
    await handlers.message({ request: 'a' })
    assert.equal(sent[1].document, 'first')
    assert.equal(sent[1].request, 'a')
    assert.equal(sent[1].top, 128)
    frame.documentId = 'replacement'
    await handlers.message({ request: 'b' })
    assert.equal(port.closed, true)
    assert.equal(sent.length, 2)
})

test('inactive, private, non-scrollable and mid-page tabs cannot start', async () => {
    for (const condition of ['inactive', 'private', 'short', 'middle']) {
        const { tab, frame, handlers, sent } = fixture()
        if (condition === 'inactive') tab.active = false
        if (condition === 'private') tab.incognito = true
        if (condition === 'short') frame.result.height = frame.result.view
        if (condition === 'middle') frame.result.top = 20
        await handlers.click(tab)
        assert.equal(sent.length, 0)
    }
})

test('cancel, navigation and switching tabs suppress pending replies', async () => {
    for (const event of ['click', 'update', 'switch']) {
        const { tab, handlers, port, sent } = fixture()
        await handlers.click(tab)
        const pending = handlers.message({ request: 'late' })
        if (event === 'click') await handlers.click(tab)
        if (event === 'update') handlers.update(tab.id, { status: 'loading' })
        if (event === 'switch') handlers.switch({ tabId: 2 })
        await pending
        assert.equal(port.closed, true)
        assert.equal(sent.length, 1)
    }
})
