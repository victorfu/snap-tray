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

if (typeof module !== 'undefined') module.exports = geometry
