#include "tools/ToolManager.h"
#include "region/ShapeAnnotationEditor.h"
#include "region/TextAnnotationEditor.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolWidthSlot.h"
#include "tools/handlers/AllHandlers.h"

#include <QPainter>
#include <utility>

ToolManager::ToolManager(QObject* parent)
    : QObject(parent)
    , m_context(std::make_unique<ToolContext>())
{
    // Set up the repaint callback to emit our signal
    m_context->requestRepaint = [this]() {
        emit needsRepaint();
    };
}

ToolManager::~ToolManager() = default;

void ToolManager::registerHandler(std::unique_ptr<IToolHandler> handler) {
    if (handler) {
        ToolId id = handler->toolId();
        m_handlers[id] = std::move(handler);
    }
}

void ToolManager::registerDefaultHandlers(const QCursor& selectionCursor) {
    // Register all default tool handlers
    registerHandler(std::make_unique<SelectionToolHandler>(selectionCursor));
    registerHandler(std::make_unique<PencilToolHandler>());
    registerHandler(std::make_unique<MarkerToolHandler>());
    registerHandler(std::make_unique<ArrowToolHandler>());
    registerHandler(std::make_unique<PolylineToolHandler>());
    registerHandler(std::make_unique<ShapeToolHandler>());
    registerHandler(std::make_unique<MosaicToolHandler>());
    registerHandler(std::make_unique<EraserToolHandler>());
    registerHandler(std::make_unique<StepBadgeToolHandler>());
    registerHandler(std::make_unique<EmojiStickerToolHandler>());
    registerHandler(std::make_unique<TextToolHandler>());
    registerHandler(std::make_unique<CropToolHandler>());
    registerHandler(std::make_unique<CutOutToolHandler>());
    registerHandler(std::make_unique<MeasureToolHandler>());
}

void ToolManager::setCurrentTool(ToolId id) {
    if (m_currentToolId == id) {
        return;
    }

    // Deactivate current handler
    if (auto* current = currentHandler()) {
        current->onDeactivate(m_context.get());
    }

    m_currentToolId = id;

    // Activate new handler
    if (auto* newHandler = currentHandler()) {
        newHandler->onActivate(m_context.get());
    }

    emit toolChanged(m_currentToolId);
}

IToolHandler* ToolManager::currentHandler() {
    return handler(m_currentToolId);
}

IToolHandler* ToolManager::handler(ToolId id) {
    auto it = m_handlers.find(id);
    if (it != m_handlers.end()) {
        return it->second.get();
    }
    return nullptr;
}

void ToolManager::handleMousePress(const QPoint& pos, Qt::KeyboardModifiers modifiers) {
    handleMousePress(QPointF(pos), modifiers);
}

void ToolManager::handleMousePress(const QPointF& pos, Qt::KeyboardModifiers modifiers) {
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    m_context->pressModifiers = modifiers;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    if (auto* h = currentHandler()) {
        m_wasDrawing = h->isDrawing();
        h->onMousePressF(m_context.get(), pos);
        if (!m_wasDrawing && h->isDrawing()) {
            emit drawingStarted();
        }
    }
}

void ToolManager::handleMouseMove(const QPoint& pos, Qt::KeyboardModifiers modifiers) {
    handleMouseMove(QPointF(pos), modifiers);
}

void ToolManager::handleMouseMove(const QPointF& pos, Qt::KeyboardModifiers modifiers) {
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    if (auto* h = currentHandler()) {
        h->onMouseMoveF(m_context.get(), pos);
    }
}

void ToolManager::handleMouseRelease(const QPoint& pos, Qt::KeyboardModifiers modifiers) {
    handleMouseRelease(QPointF(pos), modifiers);
}

void ToolManager::handleMouseRelease(const QPointF& pos, Qt::KeyboardModifiers modifiers) {
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    if (auto* h = currentHandler()) {
        bool wasDrawing = h->isDrawing();
        h->onMouseReleaseF(m_context.get(), pos);
        if (wasDrawing && !h->isDrawing()) {
            emit drawingFinished();
        }
    }
}

void ToolManager::handleDoubleClick(const QPoint& pos) {
    if (auto* h = currentHandler()) {
        bool wasDrawing = h->isDrawing();
        h->onDoubleClick(m_context.get(), pos);
        if (wasDrawing && !h->isDrawing()) {
            emit drawingFinished();
        }
    }
}

bool ToolManager::handleTextInteractionPress(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    auto it = m_handlers.find(ToolId::Text);
    if (it == m_handlers.end()) {
        return false;
    }

    auto* textHandler = dynamic_cast<TextToolHandler*>(it->second.get());
    if (!textHandler) {
        return false;
    }

    return textHandler->handleInteractionPress(m_context.get(), pos, false);
}

bool ToolManager::handleTextInteractionMove(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    auto it = m_handlers.find(ToolId::Text);
    if (it == m_handlers.end()) {
        return false;
    }

    auto* textHandler = dynamic_cast<TextToolHandler*>(it->second.get());
    if (!textHandler) {
        return false;
    }

    return textHandler->handleInteractionMove(m_context.get(), pos);
}

bool ToolManager::handleTextInteractionRelease(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    auto it = m_handlers.find(ToolId::Text);
    if (it == m_handlers.end()) {
        return false;
    }

    auto* textHandler = dynamic_cast<TextToolHandler*>(it->second.get());
    if (!textHandler) {
        return false;
    }

    return textHandler->handleInteractionRelease(m_context.get(), pos);
}

bool ToolManager::handleTextInteractionDoubleClick(const QPoint& pos)
{
    auto it = m_handlers.find(ToolId::Text);
    if (it == m_handlers.end()) {
        return false;
    }

    auto* textHandler = dynamic_cast<TextToolHandler*>(it->second.get());
    if (!textHandler) {
        return false;
    }

    return textHandler->handleInteractionDoubleClick(m_context.get(), pos);
}

bool ToolManager::handleShapeInteractionPress(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    auto it = m_handlers.find(ToolId::Shape);
    if (it == m_handlers.end()) {
        return false;
    }

    auto* shapeHandler = dynamic_cast<ShapeToolHandler*>(it->second.get());
    if (!shapeHandler) {
        return false;
    }

    return shapeHandler->handleInteractionPress(m_context.get(), pos);
}

bool ToolManager::handleShapeInteractionMove(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    auto it = m_handlers.find(ToolId::Shape);
    if (it == m_handlers.end()) {
        return false;
    }

    auto* shapeHandler = dynamic_cast<ShapeToolHandler*>(it->second.get());
    if (!shapeHandler) {
        return false;
    }

    return shapeHandler->handleInteractionMove(m_context.get(), pos);
}

bool ToolManager::handleShapeInteractionRelease(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    m_context->shiftPressed = modifiers & Qt::ShiftModifier;
    if (m_context->annotationLayer) m_context->annotationLayer->snapController().setInputModifiers(modifiers);
    auto it = m_handlers.find(ToolId::Shape);
    if (it == m_handlers.end()) {
        return false;
    }

    auto* shapeHandler = dynamic_cast<ShapeToolHandler*>(it->second.get());
    if (!shapeHandler) {
        return false;
    }

    return shapeHandler->handleInteractionRelease(m_context.get(), pos);
}

void ToolManager::drawCurrentPreview(QPainter& painter) const {
    auto it = m_handlers.find(m_currentToolId);
    if (it != m_handlers.end()) {
        it->second->drawPreview(painter);
    }
}

bool ToolManager::isDrawing() const {
    auto it = m_handlers.find(m_currentToolId);
    if (it != m_handlers.end()) {
        return it->second->isDrawing();
    }
    return false;
}

void ToolManager::cancelDrawing() {
    if (auto* h = currentHandler()) {
        h->cancelDrawing();
    }
}

bool ToolManager::cancelAnnotationInteraction()
{
    bool cancelled = false;
    if (auto* text = m_context->textAnnotationEditor;
        text && (text->isDragging() || text->isTransforming())) {
        text->cancelInteraction();
        cancelled = true;
    }
    if (auto* shape = m_context->shapeAnnotationEditor;
        shape && (shape->isDragging() || shape->isTransforming())) {
        shape->cancelInteraction();
        cancelled = true;
    }
    return cancelled;
}

bool ToolManager::handleEscape() {
    if (auto* h = currentHandler()) {
        if (h->handleEscape(m_context.get())) {
            return true;
        }
    }

    if (m_context && m_context->annotationLayer &&
        m_context->annotationLayer->selectedIndex() >= 0) {
        m_context->annotationLayer->clearSelection();
        m_context->repaint();
        return true;
    }

    return false;
}

void ToolManager::setAnnotationLayer(AnnotationLayer* layer) {
    m_context->annotationLayer = layer;
}

void ToolManager::setSourcePixmap(SharedPixmap pixmap) {
    m_context->sourcePixmap = std::move(pixmap);
}

void ToolManager::setDevicePixelRatio(qreal dpr) {
    m_context->devicePixelRatio = dpr;
}

void ToolManager::setInlineTextEditor(InlineTextEditor* editor)
{
    m_context->inlineTextEditor = editor;
}

void ToolManager::setTextAnnotationEditor(TextAnnotationEditor* editor)
{
    m_context->textAnnotationEditor = editor;
}

void ToolManager::setShapeAnnotationEditor(ShapeAnnotationEditor* editor)
{
    m_context->shapeAnnotationEditor = editor;
}

void ToolManager::setTextEditingBounds(const QRect& bounds)
{
    m_context->textEditingBounds = bounds;
}

void ToolManager::setTextColorSyncCallback(std::function<void(const QColor&)> callback)
{
    m_context->syncColorToHost = std::move(callback);
}

void ToolManager::setHostFocusCallback(std::function<void()> callback)
{
    m_context->requestHostFocus = std::move(callback);
}

void ToolManager::setTextReEditStartedCallback(std::function<void()> callback)
{
    m_context->notifyTextReEditStarted = std::move(callback);
}

void ToolManager::setColor(const QColor& color) {
    m_context->color = color;
}

void ToolManager::setWidth(int width) {
    if (widthSlotForTool(currentTool()) == WidthSlot::MosaicBrush) {
        m_context->mosaicWidth = width;
    } else {
        m_context->width = width;
    }
}

int ToolManager::width() const {
    return widthSlotForTool(currentTool()) == WidthSlot::MosaicBrush
        ? m_context->mosaicWidth
        : m_context->width;
}

void ToolManager::setArrowStyle(LineEndStyle style) {
    m_context->arrowStyle = style;
}

void ToolManager::setLineStyle(LineStyle style) {
    m_context->lineStyle = style;
}

void ToolManager::setShapeType(int type) {
    m_context->shapeType = type;
}

void ToolManager::setShapeFillMode(int mode) {
    m_context->shapeFillMode = mode;
}

void ToolManager::setMosaicBlurType(MosaicBlurType type) {
    m_context->mosaicBlurType = type;
}
