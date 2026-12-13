// Explicitly armed, foreground-only experiment. No debugger or host grants.
const MAX_STEPS = 32
const CHUNK = 256 * 1024
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms))
let current

// This function runs in the main frame's isolated world. Check the expected
// position in the same task that issues a downward scroll.
function sample(previous, target) {
    const root = document.scrollingElement
    const view = visualViewport
    if (!root || !document.hasFocus() || document.visibilityState !== 'visible'
        || view.scale !== 1 || view.pageTop !== root.scrollTop || view.pageLeft !== 0
        || view.width !== innerWidth || view.height !== innerHeight || root.scrollWidth !== innerWidth)
        return { error: 'viewport' }
    if (document.readyState !== 'complete' || document.fonts.status !== 'loaded'
        || Array.from(document.images).some(i => !i.complete || (i.currentSrc && !i.naturalWidth)))
        return { error: 'loading' }
    const g = { width: innerWidth, view: innerHeight, height: root.scrollHeight,
        dpr: devicePixelRatio, top: root.scrollTop }
    if (previous && Object.keys(g).some(k => previous[k] !== g[k])) return { error: 'geometry_changed' }
    if (target !== null) {
        if (!previous || target <= g.top || target > g.height - g.view
            || (target - g.top) * 2 >= g.view) return { error: 'bad_step' }
        // scrollHeight is integer CSS pixels. Let Chrome clamp the last
        // jump to the real bottom, then require exact readback. A half
        // CSS pixel left on a Retina display must block publication.
        const top = target === g.height - g.view ? g.height : target
        window.scrollTo({ top, behavior: 'instant' })
    }
    return g
}

function guard(s) {
    if (current !== s) throw Error('cancelled')
}

async function observe(s, previous, target = null) {
    guard(s)
    const tab = await chrome.tabs.get(s.id)
    guard(s)
    if (!tab.active || tab.discarded || tab.incognito || tab.windowId !== s.windowId)
        throw Error('inactive')
    const [frame] = await chrome.scripting.executeScript({
        target: s.document ? { tabId: s.id, documentIds: [s.document] } : { tabId: s.id, frameIds: [0] },
        world: 'ISOLATED', func: sample, args: [previous, target]
    })
    guard(s)
    if (!frame?.documentId || frame.frameId !== 0 || (s.document && frame.documentId !== s.document))
        throw Error('document_changed')
    s.document = frame.documentId
    if (frame.result.error) throw Error(frame.result.error)
    return frame.result
}

function plan(g) {
    const step = Math.floor(g.view / 2) - 1
    const end = g.height - g.view
    if (g.top !== 0 || end <= 0 || step <= 0) throw Error('unsupported_root')
    if (![1, 2].includes(g.dpr) || g.width * g.height * g.dpr ** 2 > 48 * 1024 * 1024
        || g.width * g.dpr > 16384 || g.height * g.dpr > 32767 || Math.ceil(end / step) > MAX_STEPS)
        throw Error('budget')
    const positions = [0]
    while (positions.at(-1) < end) positions.push(Math.min(end, positions.at(-1) + step))
    return positions
}

// Hashes veto ambiguous shifts. Only actual pixels can confirm a seam.
function rowHashes(pixels, width) {
    const hashes = new Uint32Array(pixels.length / width)
    for (let y = 0; y < hashes.length; y++) {
        let hash = 2166136261
        for (let x = 0; x < width; x++) hash = Math.imul(hash ^ pixels[y * width + x], 16777619)
        hashes[y] = hash
    }
    return hashes
}

function verify(a, b, width, shift) {
    const height = a.length / width
    if (a.length !== b.length || !Number.isInteger(height) || !Number.isInteger(shift)
        || shift <= 0 || shift * 2 >= height) throw Error('short_overlap')
    const offset = shift * width
    for (let i = offset; i < a.length; i++) {
        if (a[i] !== b[i - offset]) throw Error('overlap_changed')
    }
    const before = rowHashes(a, width), after = rowHashes(b, width)
    if (new Set(before.subarray(shift)).size < 8) throw Error('weak_overlap')
    for (let delta = 0; delta * 2 < height; delta++) {
        if (delta === shift) continue
        let y = delta
        while (y < height && before[y] === after[y - delta]) y++
        if (y === height) throw Error('ambiguous_overlap')
    }
}

async function snapshot(s, expected) {
    await observe(s, expected)
    guard(s)
    const png = await chrome.tabs.captureVisibleTab(s.windowId, { format: 'png' })
    await observe(s, expected)
    if (!png.startsWith('data:image/png;base64,')) throw Error('format')
    return png
}

async function measure(s) {
    const g = await observe(s, null)
    const positions = plan(g)
    const width = g.width * g.dpr, height = g.view * g.dpr
    const canvas = new OffscreenCanvas(width, g.height * g.dpr)
    const output = canvas.getContext('2d', { willReadFrequently: true })
    const frame = new OffscreenCanvas(width, height).getContext('2d', { willReadFrequently: true })
    const pixels = (ctx, top, rows) => new Uint32Array(ctx.getImageData(0, top, width, rows).data.buffer)
    let written = 0, captureMs = 0
    for (const top of positions) {
        if (written) await observe(s, s.last, top)
        const expected = { ...g, top }
        // Allow overlay scrollbars to fade. Timing alone never proves stability.
        await sleep(1250)
        const start = performance.now()
        const png = await snapshot(s, expected)
        captureMs += Math.round(performance.now() - start)
        await sleep(550)
        if (await snapshot(s, expected) !== png) throw Error('raster_changed')
        const bytes = Uint8Array.fromBase64(png.split(',')[1])
        const image = await createImageBitmap(new Blob([bytes], { type: 'image/png' }))
        try {
            guard(s)
            if (image.width !== width || image.height !== height) throw Error('dimensions')
            const y = top * g.dpr, overlap = written - y
            if (written) {
                frame.clearRect(0, 0, width, height)
                frame.drawImage(image, 0, 0)
                verify(pixels(output, written - height, height), pixels(frame, 0, height),
                       width, height - overlap)
            }
            const rows = height - overlap
            output.drawImage(image, 0, overlap, width, rows, 0, written, width, rows)
            written += rows
        } finally {
            image.close()
        }
        s.last = expected
        if (written === canvas.height) s.endpoint = png
    }
    if (written !== canvas.height) throw Error('endpoint')
    const blob = await canvas.convertToBlob({ type: 'image/png' })
    guard(s)
    if (blob.size > 48 * 1024 * 1024) throw Error('budget')
    s.data = new Uint8Array(await blob.arrayBuffer()).toBase64()
    return { ...g, originalView: g.view, tiles: positions.length, captureMs, chars: s.data.length }
}

function stop(s, text = 'STOP') {
    if (current !== s) return
    current = null
    clearTimeout(s.timer)
    s.port.disconnect()
    s.data = s.endpoint = null
    chrome.action.setBadgeText({ tabId: s.id, text }).catch(() => {})
}

async function respond(s, m) {
    if (current !== s) return
    if (!m.request) return stop(s, m.saved ? 'PNG' : 'ERR')
    try {
        let result
        if (m.request === 'measure' && !s.started) {
            s.started = true
            result = await measure(s)
        } else if (m.request === 'chunk' && s.data && s.offset < s.data.length) {
            const chunk = s.data.slice(s.offset, s.offset + CHUNK)
            result = { offset: s.offset, chunk }
            s.offset += chunk.length
        } else if (m.request === 'commit' && s.data && s.offset === s.data.length) {
            await sleep(550)
            if (await snapshot(s, s.last) !== s.endpoint) throw Error('endpoint_changed')
            result = { ready: true }
        } else throw Error('protocol')
        guard(s)
        s.port.postMessage({ request: m.request, ...result })
    } catch (e) {
        if (current === s) s.port.postMessage({ request: m.request,
            error: /^[a-z_]+$/.test(e.message) ? e.message : 'browser_error' })
    }
}

chrome.action.onClicked.addListener(tab => {
    if (current) return stop(current)
    if (tab.incognito || !tab.active || !/^https?:\/\//.test(tab.url || '')) return
    const port = chrome.runtime.connectNative('org.snaptray.scroll_probe')
    const s = current = { id: tab.id, windowId: tab.windowId, port, offset: 0 }
    s.timer = setTimeout(() => stop(s, 'ERR'), 100000)
    port.onDisconnect.addListener(() => stop(s, 'ERR'))
    port.onMessage.addListener(m => respond(s, m))
    chrome.action.setBadgeText({ tabId: tab.id, text: 'RUN' })
    port.postMessage({ start: 'viewport' })
})
chrome.tabs.onActivated.addListener(({ tabId }) => {
    if (current && current.id !== tabId) stop(current)
})
chrome.tabs.onUpdated.addListener((id, change) => {
    if (current?.id === id && (change.status === 'loading' || change.url)) stop(current)
})
chrome.tabs.onRemoved.addListener(id => { if (current?.id === id) stop(current) })
