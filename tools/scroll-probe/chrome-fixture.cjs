// Research controller for a trusted local HTML fixture in a disposable Chrome
// profile. Requires Playwright. Never attach to an existing browser.
const { chromium } = require('playwright')
const { spawn } = require('node:child_process')
const { createInterface } = require('node:readline')
const { pathToFileURL } = require('node:url')
const { resolve } = require('node:path')

function geometry() {
    const root = document.scrollingElement
    const view = window.visualViewport
    return {
        active: document.hasFocus() && document.visibilityState === 'visible'
            && view.scale === 1 && view.pageTop === root.scrollTop && view.pageLeft === 0
            && root.scrollWidth === innerWidth && view.width === innerWidth && view.height === innerHeight,
        window: { x: screenX, y: screenY, width: outerWidth, height: outerHeight },
        width: innerWidth, view: innerHeight, top: root.scrollTop, height: root.scrollHeight,
        scale: devicePixelRatio, document: String(performance.timeOrigin)
    }
}

async function run(context, probe, fixture, name) {
    const page = context.pages()[0]
    await page.goto(pathToFileURL(resolve(fixture)).href)
    await page.bringToFront()
    const session = await context.browser().newBrowserCDPSession()
    const { processInfo } = await session.send('SystemInfo.getProcessInfo')
    const pid = processInfo.find(p => p.type === 'browser').id
    let changed = false
    page.on('framenavigated', () => { changed = true })
    console.error('Place pointer inside fixture', pid, await page.evaluate(geometry))
    const child = spawn(resolve(probe), ['measure', '--delay', '5', '--attempts', '6',
        '--chrome-geometry', '--auto-capture', '--adaptive-step', '--interval', '0',
        '--frames-dir', name, '--content-output', name + '.png'], { stdio: ['pipe', 'inherit', 'pipe'] })
    const exit = new Promise((done, fail) => {
        child.once('error', fail)
        child.once('close', code => done(code ?? 1))
    })
    child.stdin.on('error', () => child.kill())
    for await (const line of createInterface({ input: child.stderr })) {
        if (!line.startsWith('chrome-geometry ')) {
            console.error(line)
            continue
        }
        const sample = await page.evaluate(geometry).catch(() => null)
        const request = line.split(' ')[1]
        child.stdin.write(JSON.stringify(changed ? {} : { ...sample, pid, request }) + '\n')
    }
    process.exitCode = await exit
}

async function main() {
    if (process.argv.length !== 5) throw Error('Expected probe, local HTML fixture and output stem')
    const context = await chromium.launchPersistentContext('', {
        channel: 'chrome', headless: false, viewport: null,
        ignoreDefaultArgs: ['--enable-automation'],
        args: ['--window-size=960,776', '--window-position=150,60']
    })
    try { await run(context, ...process.argv.slice(2)) }
    finally { await context.close() }
}
main().catch(error => { console.error(error); process.exitCode = 1 })
