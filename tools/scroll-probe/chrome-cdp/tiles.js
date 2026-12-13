// Avoid the reproducible duplicated rows beyond 16K physical pixels in
// single Chrome 159 captures. No wheel events or inferred displacement.
const SINGLE_LIMIT = 16384
const TILE_HEIGHT = 3072
const TILE_STEP = 1472

function tileOrigins(height) {
    const origins = [0]
    while (origins.at(-1) + TILE_HEIGHT < height)
        origins.push(Math.min(origins.at(-1) + TILE_STEP, height - TILE_HEIGHT))
    return origins
}

function verifyOverlap(first, next, width) {
    if (first.length !== next.length || first.length <= width * TILE_HEIGHT / 2
        || first.length % width !== 0) throw Error('short_overlap')
    const distinct = new Set()
    for (let i = 0; i < first.length;) {
        let hash = 2166136261
        for (let x = 0; x < width; x++, i++) {
            if (first[i] !== next[i]) throw Error('tile_disagrees')
            hash = Math.imul(hash ^ first[i], 16777619)
        }
        distinct.add(hash)
    }
    if (distinct.size < 8) throw Error('weak_overlap')
}

async function tiledCapture(g, capture) {
    const width = g.width * g.dpr
    const height = g.height * g.dpr
    if (width > SINGLE_LIMIT || height > 32767 || width * height > 48 * 1024 * 1024)
        throw Error('tile_budget')
    const origins = tileOrigins(height)
    const canvas = new OffscreenCanvas(width, height)
    const context = canvas.getContext('2d', { willReadFrequently: true })
    const tile = new OffscreenCanvas(width, TILE_HEIGHT).getContext('2d', { willReadFrequently: true })
    const pixels = (ctx, y, rows) => new Uint32Array(ctx.getImageData(0, y, width, rows).data.buffer)
    let bottom = 0
    for (const y of origins) {
        const data = await capture(y / g.dpr, TILE_HEIGHT / g.dpr)
        const png = new Blob([Uint8Array.fromBase64(data)], { type: 'image/png' })
        const bitmap = await createImageBitmap(png)
        try {
            if (bitmap.width !== width || bitmap.height !== TILE_HEIGHT) throw Error('tile_dimensions')
            const overlap = bottom - y
            if (bottom) {
                tile.clearRect(0, 0, width, TILE_HEIGHT)
                tile.drawImage(bitmap, 0, 0)
                verifyOverlap(pixels(context, y, overlap), pixels(tile, 0, overlap), width)
            }
            const rows = TILE_HEIGHT - overlap
            context.drawImage(bitmap, 0, overlap, width, rows, 0, bottom, width, rows)
            bottom += rows
        } finally {
            bitmap.close()
        }
    }
    if (bottom !== height) throw Error('tile_gap')
    const result = await canvas.convertToBlob({ type: 'image/png' })
    return { data: new Uint8Array(await result.arrayBuffer()).toBase64(), tiles: origins.length }
}
