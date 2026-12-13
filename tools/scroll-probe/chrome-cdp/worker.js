importScripts('tiles.js')

// Separate, opt-in research extension. The native side cannot supply CDP
// commands, target IDs, URLs, scripts or destinations.
const MAX_PIXELS = 64 * 1024 * 1024
const MAX_BASE64 = 64 * 1024 * 1024
const CHUNK = 256 * 1024
let current

// Main frame, isolated world. Only an explicitly armed first sample may
// initiate lazy image loads. Never scroll or synthesize input.
async function inspectRoot(preload = false) {
    const root = document.scrollingElement
    const view = visualViewport
    if (!root || !document.hasFocus() || document.visibilityState !== 'visible'
        || view.scale !== 1 || view.pageLeft !== 0 || view.pageTop !== root.scrollTop
        || view.width !== innerWidth || view.height !== innerHeight) return { error: 'viewport' }
    if (document.readyState !== 'complete' || document.fonts.status !== 'loaded')
        return { error: 'loading' }
    const size = () => ({ width: root.scrollWidth, height: root.scrollHeight, top: root.scrollTop,
        view: innerHeight, viewportWidth: innerWidth, dpr: devicePixelRatio })
    const original = size()
    if (original.height <= innerHeight || original.width !== innerWidth) return { error: 'unsupported_root' }
    if (![1, 2].includes(original.dpr) || original.width * original.height * original.dpr ** 2 > 64 * 1024 * 1024)
        return { error: 'scale_or_budget' }
    const pending = image => !image.complete || ((image.currentSrc || image.src || image.srcset) && !image.naturalWidth)
    const targets = Array.from(document.images).filter(pending)
    if (targets.length) {
        if (!preload || targets.length > 32 || targets.some(img => img.loading !== 'lazy'))
            return { error: 'image_pending' }
        const saved = targets.map(img => img.getAttribute('loading'))
        let timer
        try {
            for (const image of targets) image.loading = 'eager'
            await Promise.race([
                Promise.all(targets.map(image => image.decode())),
                new Promise((_, reject) => { timer = setTimeout(reject, 5000) })
            ])
        } catch {
            return { error: 'image_pending' }
        } finally {
            clearTimeout(timer)
            targets.forEach((image, i) => {
                if (image.getAttribute('loading') === 'eager') image.setAttribute('loading', saved[i])
            })
        }
        if (!document.hasFocus() || document.visibilityState !== 'visible'
            || JSON.stringify(size()) !== JSON.stringify(original)) return { error: 'preload_reflow' }
        if (Array.from(document.images).some(pending)) return { error: 'image_pending' }
    }
    // Classify anchored content for review, without removing it from the
    // screenshot or excluding any of its pixels from comparisons.
    const nodes = document.body?.querySelectorAll('*')
    if (!nodes || nodes.length > 30000) return { error: 'layout_budget' }
    let fixed = 0, sticky = 0, panes = 0
    for (const node of nodes) {
        const style = getComputedStyle(node)
        if (style.visibility !== 'visible' || style.display === 'none') continue
        if (style.position === 'fixed' && node.getClientRects().length) fixed++
        if (style.position === 'sticky' && node.getClientRects().length) sticky++
        if ((style.overflowY === 'auto' || style.overflowY === 'scroll')
            && node.clientHeight > 0 && node.scrollHeight > node.clientHeight) panes++
    }
    return { ...original, fixed, sticky, panes, preloaded: targets.length }
}

function check(s) {
    if (s !== current || s.stopped) throw Error('cancelled')
}

async function command(s, method, params = {}) {
    check(s)
    const result = await chrome.debugger.sendCommand(s.target, method, params)
    check(s)
    return result
}

async function inspect(s, preload = false) {
    check(s)
    const tab = await chrome.tabs.get(s.id)
    if (!tab.active || tab.windowId !== s.windowId || tab.incognito || tab.discarded) throw Error('inactive')
    const target = s.document ? { tabId: s.id, documentIds: [s.document] } : { tabId: s.id, frameIds: [0] }
    const [frame] = await chrome.scripting.executeScript({ target, world: 'ISOLATED', func: inspectRoot, args: [preload] })
    if (!frame?.documentId || frame.frameId !== 0 || (s.document && frame.documentId !== s.document))
        throw Error('document_changed')
    s.document = frame.documentId
    const { preloaded, ...g } = frame.result
    if (preload) s.preloaded = preloaded
    if (g.error) throw Error(g.error)
    if (g.width !== g.viewportWidth || g.height <= g.view) throw Error('unsupported_root')
    if (![1, 2].includes(g.dpr) || g.width * g.height * g.dpr ** 2 > MAX_PIXELS)
        throw Error('scale_or_budget')
    return g
}

async function geometry(s) {
    const g = await inspect(s)
    const { cssContentSize: rect } = await command(s, 'Page.getLayoutMetrics')
    if (rect.x !== 0 || rect.y !== 0 || rect.width !== g.width || rect.height !== g.height)
        throw Error('bounds_disagree')
    if (s.initial && Object.keys(g).some(key => g[key] !== s.initial[key])) throw Error('geometry_changed')
    s.initial = g
    return g
}

async function measure(s, preload) {
    const before = await inspect(s, preload)
    check(s)
    s.attachTask = chrome.debugger.attach(s.target, '1.3').then(() => { s.attached = true })
    await s.attachTask
    // The browser's debugger notification can resize the viewport. Wait
    // before choosing a clip. A reflow or scroll change is never accepted.
    await new Promise(resolve => setTimeout(resolve, 350))
    const g = await geometry(s)
    if (['width', 'height', 'top', 'dpr'].some(key => g[key] !== before[key]))
        throw Error('attach_reflow')
    await new Promise(resolve => setTimeout(resolve, 100))
    await geometry(s)
    let captureMs = 0
    const capture = async (y, height) => {
        const params = { format: 'png', fromSurface: true, captureBeyondViewport: true,
            clip: { x: 0, y, width: g.width, height, scale: 1 } }
        const start = performance.now()
        const { data } = await command(s, 'Page.captureScreenshot', params)
        captureMs += Math.round(performance.now() - start)
        if (!data || data.length > MAX_BASE64) throw Error('png_budget')
        await geometry(s)
        if ((await command(s, 'Page.captureScreenshot', params)).data !== data) throw Error('raster_changed')
        await geometry(s)
        return data
    }
    const { data, tiles } = Math.max(g.width, g.height) * g.dpr > SINGLE_LIMIT
        ? await tiledCapture(g, capture)
        : { data: await capture(0, g.height), tiles: 1 }
    if (!data || data.length > MAX_BASE64) throw Error('png_budget')
    s.data = data
    s.offset = 0
    return { ...g, preloaded: s.preloaded || 0, tiles, originalView: before.view, captureMs, chars: data.length }
}

async function close(s, badge) {
    if (s !== current || s.stopped) return
    s.stopped = true
    clearTimeout(s.timer)
    s.port.disconnect()
    s.data = null
    if (s.attachTask) await s.attachTask.catch(() => {})
    if (s.attached) await chrome.debugger.detach(s.target).catch(() => {})
    current = undefined
    await chrome.action.setBadgeText({ tabId: s.id, text: badge }).catch(() => {})
}

async function respond(s, message) {
    if (s !== current || s.stopped) return
    if (!message.request) return close(s, message.saved ? 'PNG' : 'ERR')
    const request = message.request
    try {
        let reply
        if (request === 'measure' && !s.started) {
            s.started = true
            reply = await measure(s, message.preload === true)
        } else if (request === 'chunk' && s.data && s.offset < s.data.length) {
            const chunk = s.data.slice(s.offset, s.offset + CHUNK)
            reply = { offset: s.offset, chunk }
            s.offset += chunk.length
        } else if (request === 'commit' && s.data && s.offset === s.data.length) {
            await geometry(s)
            reply = { ready: true }
        } else throw Error('protocol')
        check(s)
        s.port.postMessage({ request, ...reply })
    } catch (e) {
        if (!s.stopped) s.port.postMessage({ request, error: /^[a-z_]+$/.test(e.message) ? e.message : 'browser_error' })
    }
}

chrome.action.onClicked.addListener(tab => {
    if (current) return close(current, 'STOP')
    if (tab.incognito || !tab.active || !/^https?:\/\//.test(tab.url || '')) return
    const port = chrome.runtime.connectNative('org.snaptray.scroll_probe')
    const s = current = { id: tab.id, target: { tabId: tab.id }, windowId: tab.windowId, port }
    s.timer = setTimeout(() => close(s, 'ERR'), 45000)
    port.onDisconnect.addListener(() => close(s, 'ERR'))
    port.onMessage.addListener(message => respond(s, message))
    chrome.action.setBadgeText({ tabId: tab.id, text: 'RUN' })
    port.postMessage({ start: 'cdp' })
})

chrome.debugger.onDetach.addListener(target => {
    if (current?.id === target.tabId) {
        current.attached = false
        close(current, 'STOP')
    }
})
chrome.tabs.onActivated.addListener(({ tabId }) => {
    if (current && current.id !== tabId) close(current, 'STOP')
})
chrome.tabs.onUpdated.addListener((id, change) => {
    if (current?.id === id && (change.status === 'loading' || change.url)) close(current, 'STOP')
})
chrome.tabs.onRemoved.addListener(id => {
    if (current?.id === id) close(current, 'STOP')
})
