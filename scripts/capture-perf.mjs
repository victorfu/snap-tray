// Read a single SnapTray run from stdin. Only numeric timings leave the parser.
import { createInterface } from 'node:readline';
import assert from 'node:assert/strict';

async function collect(lines, samples) {
    const seen = new Set();
    const captures = new Map();
    function append(key, value) {
        if (!samples.has(key)) samples.set(key, []);
        samples.get(key).push(value);
    }
    const required = ['Capture.revealed', 'Capture.showReturned', 'Capture.backgroundPainted'];
    for await (const line of lines) {
        const scope = line.match(/\bCapturePerf(?:Scope)? ([\w.]+) elapsedMs=(\d+(?:\.\d+)?)(?=\s|$)/);
        const toolbar = line.match(/\bToolbarTiming id=(\d+) elapsedMs=(\d+(?:\.\d+)?) stage=([\w.]+)/);
        if (!scope && !toolbar) continue;
        const key = scope ? scope[1] : 'Toolbar.' + toolbar[3];
        if (toolbar) {
            const id = toolbar[1] + '/' + key;
            if (seen.has(id)) continue;
            seen.add(id);
        }
        const value = Number((scope ?? toolbar)[2]);
        if (!Number.isFinite(value)) continue;
        const capture = line.match(/\bcapture=(\d+)\b/);
        if (capture && key.startsWith('Capture.')) {
            const id = capture[1];
            if (!captures.has(id)) captures.set(id, new Map());
            const stages = captures.get(id);
            if (stages.has(key)) continue;
            stages.set(key, value);
        }
        append(key, value);
    }
    // Log lines can interleave. Keep early presses separate from presses
    // that demonstrate input handling after all three software milestones.
    for (const stages of captures.values()) {
        if (!required.every(stage => stages.has(stage))) continue;
        const painted = Math.max(...required.map(stage => stages.get(stage)));
        append('Capture.showAndPaint', painted);
        const press = stages.get('Capture.selectionPressAccepted');
        if (press === undefined) continue;
        append(press < painted ? 'Capture.pressBeforeShowAndPaint' : 'Capture.pressAfterShowAndPaint', press);
    }
}

function stats(values) {
    values.sort((a, b) => a - b);
    const rank = p => values[Math.ceil(p * values.length) - 1];
    return [values.length, rank(0.5), rank(0.95), values.at(-1)];
}

const samples = new Map();
if (process.argv[2] === '--self-test') {
    const frame = 'ToolbarTiming id=1 elapsedMs=5.125 stage=firstFrameSwapped';
    await collect(['unknown', 'CapturePerfScope A elapsedMs=0 detail=test',
        'CapturePerf A elapsedMs=0.125', 'CapturePerfScope A elapsedMs=-1',
        frame, frame, 'ToolbarTiming id=2 elapsedMs=4.750 stage=firstFrameSwapped'], samples);
    assert.equal(samples.size, 2);
    assert.deepEqual(stats(samples.get('A')), [2, 0, 0.125, 0.125]);
    assert.deepEqual(stats(samples.get('Toolbar.firstFrameSwapped')), [2, 4.75, 5.125, 5.125]);
    await collect(['CapturePerf Capture.revealed elapsedMs=3 capture=1',
        'CapturePerf Capture.showReturned elapsedMs=4 capture=1',
        'CapturePerf Capture.backgroundPainted elapsedMs=12 capture=2',
        'CapturePerf Capture.backgroundPainted elapsedMs=6 capture=1',
        'CapturePerf Capture.backgroundPainted elapsedMs=9 capture=1',
        'CapturePerf Capture.revealed elapsedMs=2 capture=2',
        'CapturePerf Capture.showReturned elapsedMs=15 capture=2',
        'CapturePerf Capture.revealed elapsedMs=50 capture=3',
        'CapturePerf Capture.selectionPressAccepted elapsedMs=7 capture=1',
        'CapturePerf Capture.selectionPressAccepted elapsedMs=20 capture=1',
        'CapturePerf Capture.selectionPressAccepted elapsedMs=14 capture=2',
        'CapturePerf Capture.selectionPressAccepted elapsedMs=55 capture=3'], samples);
    assert.deepEqual(samples.get('Capture.showAndPaint'), [6, 15]);
    assert.deepEqual(samples.get('Capture.selectionPressAccepted'), [7, 14, 55]);
    assert.deepEqual(samples.get('Capture.pressAfterShowAndPaint'), [7]);
    assert.deepEqual(samples.get('Capture.pressBeforeShowAndPaint'), [14]);
    assert.deepEqual(stats(Array.from({length: 100}, (_, i) => 100 - i)), [100, 50, 95, 100]);
    console.log('Capture performance parser checks passed.');
} else {
    await collect(createInterface({input: process.stdin, crlfDelay: Infinity}), samples);
    if (!samples.size) {
        console.error('No CapturePerfScope or ToolbarTiming samples found.');
        process.exitCode = 1;
    } else {
        console.log('stage\tcount\tp50_ms\tp95_ms\tmax_ms');
        for (const name of [...samples.keys()].sort()) {
            console.log([name, ...stats(samples.get(name))].join('\t'));
        }
    }
}
