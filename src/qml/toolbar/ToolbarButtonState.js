.pragma library

function hasSuggestions(buttonId, viewModel) {
    return !!viewModel && viewModel.suggestedTools !== undefined
        && viewModel.suggestedTools.indexOf(buttonId) >= 0
}

function isDisabled(button, viewModel) {
    if (!viewModel) return true
    if (button.isUndo) return !viewModel.canUndo
    if (button.isRedo) return !viewModel.canRedo
    if (button.isDelayedCapture) return !viewModel.canDelayCapture
    return false
}
