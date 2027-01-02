.pragma library

function hasSuggestions(buttonId, viewModel) {
    return !!viewModel && viewModel.suggestedTools !== undefined
        && viewModel.suggestedTools.indexOf(buttonId) >= 0
}

function isActive(button, viewModel) {
    if (button.iconKey === "beautify" && viewModel.beautifyActive) return true
    return button.isCutout ? viewModel.cutoutActive : button.id === viewModel.activeTool
}

function isDisabled(button, viewModel) {
    if (!viewModel) return true
    if (button.requiresPinOutput) return !viewModel.outputEnabled
    if (button.isCutout) return !viewModel.cutoutActive && !viewModel.cutoutAllowed
    if (viewModel.cutoutBusy || (button.isMosaic && viewModel.cutoutActive)) return true
    if (button.isUndo) return !viewModel.canUndo
    if (button.isRedo) return !viewModel.canRedo
    if (button.isDelayedCapture) return !viewModel.canDelayCapture
    return false
}
