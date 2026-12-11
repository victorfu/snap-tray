.pragma library

function isDisabled(button, viewModel) {
    if (!viewModel) return true
    if (button.isUndo) return !viewModel.canUndo
    if (button.isRedo) return !viewModel.canRedo
    return false
}
