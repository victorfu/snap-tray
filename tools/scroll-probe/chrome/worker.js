importScripts('geometry.js')

let current

// Capture no text, title or URL. Chrome supplies the isolated world and
// document identity. A replacement document never inherits the first grant.
async function observe(tabId, documentId) {
    const tab = await chrome.tabs.get(tabId)
    if (!tab.active || tab.discarded || tab.incognito) throw Error('inactive')
    const target = documentId ? { tabId, documentIds: [documentId] } : { tabId, frameIds: [0] }
    const [sample] = await chrome.scripting.executeScript({ target, world: 'ISOLATED', func: geometry })
    if (sample?.frameId !== 0 || !sample.documentId || !sample.result?.active
        || (documentId && sample.documentId !== documentId)) throw Error('document changed')
    return { ...sample.result, document: sample.documentId }
}

function stop(session, text = 'STOP') {
    if (current !== session) return
    current = undefined
    session.port?.disconnect()
    chrome.action.setBadgeText({ tabId: session.id, text }).catch(() => {})
}

async function begin(tab) {
    if (current) return stop(current)
    const session = current = { id: tab.id }
    try {
        const first = await observe(tab.id)
        if (current !== session) return
        if (first.top !== 0 || first.height <= first.view) return stop(session, 'TOP')
        const port = session.port = chrome.runtime.connectNative('org.snaptray.scroll_probe')
        port.onDisconnect.addListener(() => stop(session, 'ERR'))
        port.onMessage.addListener(async message => {
            if (current !== session) return
            if (!message.request) return stop(session, message.saved ? 'OK' : 'ERR')
            try {
                const sample = await observe(tab.id, first.document)
                if (current === session) port.postMessage({ ...sample, request: message.request })
            } catch { stop(session) }
        })
        chrome.action.setBadgeText({ tabId: tab.id, text: 'RUN' })
        port.postMessage({ start: true })
    } catch { stop(session, 'ERR') }
}

chrome.action.onClicked.addListener(begin)
chrome.tabs.onActivated.addListener(({ tabId }) => {
    if (current && current.id !== tabId) stop(current)
})
chrome.tabs.onRemoved.addListener(id => {
    if (current?.id === id) stop(current)
})
chrome.tabs.onUpdated.addListener((id, change) => {
    if (current?.id === id && change.status === 'loading') stop(current)
})
