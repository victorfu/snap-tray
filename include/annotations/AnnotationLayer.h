#ifndef ANNOTATIONLAYER_H
#define ANNOTATIONLAYER_H

#include <QObject>
#include <QHash>
#include <QSet>
#include <optional>
#include "annotations/ArrowBinding.h"
#include <QPainter>
#include <QPoint>
#include <QRect>
#include <QPixmap>
#include <functional>
#include <QString>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "annotations/AnnotationItem.h"
#include "annotation/AnnotationSnapController.h"
#include "annotations/AnnotationZOrder.h"
#include "annotations/RemovedAnnotationItem.h"

// Forward declarations
class TextBoxAnnotation;
class EmojiStickerAnnotation;
class ArrowAnnotation;
class ShapeAnnotation;

// Annotation layer that manages all annotations with undo/redo
class AnnotationLayer : public QObject
{
    Q_OBJECT

public:
    AnnotationSnapController& snapController() { return m_snapController; }
    using AnnotationId = std::uint64_t;
    using HistoryStateToken = std::uint64_t;
    using RemovedItem = RemovedAnnotationItem;

    enum class HistoryStateRelation {
        Current,
        UndoReachable,
        RedoReachable,
        Unreachable
    };

    static constexpr std::size_t kMaxHistoryCommands = 100;
    static constexpr std::size_t kMaxHistoryOwnedBytes = 64u * 1024u * 1024u;
    static constexpr std::size_t kMaxAnnotationCacheEntries = 8;
    static constexpr std::uint64_t kMaxAnnotationCacheBytes = 128ull * 1024ull * 1024ull;

    struct CacheStats {
        std::size_t entryCount;
        std::uint64_t retainedBytes;
    };
    CacheStats cacheStats() const { return {m_annotationCaches.size(), m_annotationCacheBytes}; }

    explicit AnnotationLayer(QObject *parent = nullptr);
    ~AnnotationLayer();

    void addItem(std::unique_ptr<AnnotationItem> item);
    // Replaces the visible snapshot without N cache rebuilds/signals. All
    // items remain visible; only the newest kMaxHistoryCommands are undoable.
    void replaceItems(std::vector<std::unique_ptr<AnnotationItem>> items);
    bool hasMosaic() const;
    void setMosaicRestoreBlocked(bool blocked) { m_blockMosaicRestore = blocked; }
    void undo();
    void redo();
    void clear();
    void draw(QPainter &painter) const;
    void translateAll(const QPointF& delta);
    // Applies a caller-provided translation to every annotation owned by the
    // layer, including history- and transaction-owned items, then invalidates
    // rendering caches once. Canvas-wide transforms must keep these hidden
    // items aligned so a later undo/redo cannot restore stale coordinates.
    void translateOwnedItems(
        const std::function<QPointF(const AnnotationItem&)>& deltaForItem);
    // Image-layout history uses a fixed generation ceiling. Newer redo
    // snapshots already use the new canvas and must not be translated again.
    // A stable (command generation, annotation id) identifies each owned slot;
    // Modify undo/redo may replace its snapshot object without changing it.
    using LayoutItemKey = QPair<quint64, quint64>;
    // Snapshot for a single layout pass. Only the keys survive history edits.
    QHash<const AnnotationItem*, LayoutItemKey> historyItemKeys() const;
    // IDs are allocated once and follow items through undo and redo.
    AnnotationId latestAnnotationId() const { return m_nextAnnotationId - 1; }
    HistoryStateToken latestHistoryGeneration() const { return m_nextHistoryState - 1; }
    // Discard only commands created on a canvas that can no longer be redone.
    void discardRedoAfter(HistoryStateToken ceiling);
    void translateLayoutOwnedItems(HistoryStateToken ceiling,
        const std::function<QPointF(LayoutItemKey, const AnnotationItem&)>& deltaForItem);
    void forEachItem(const std::function<void(AnnotationItem*)>& visitor,
                     bool includeRedoStack = false);
    // Items a Redo can bring back without anything else being undone first.
    void forEachRedoItem(const std::function<void(const AnnotationItem*)>& visitor) const;
    void forEachItem(const std::function<void(const AnnotationItem*)>& visitor,
                     bool includeRedoStack = false) const;

    bool canUndo() const;
    bool canRedo() const;
    bool isEmpty() const;
    size_t itemCount() const { return m_items.size(); }
    QRect contentBoundingRect() const;
    std::uint64_t revision() const { return m_revision; }
    HistoryStateToken historyStateToken() const { return m_currentHistoryState; }
    HistoryStateRelation historyStateRelation(HistoryStateToken token) const;
    std::size_t historyCommandCount() const
    {
        return m_undoStack.size() + m_redoStack.size();
    }
    std::size_t historyOwnedBytes() const { return m_historyOwnedBytes; }

    // Access item by index (for re-editing)
    AnnotationItem* itemAt(int index);

    // Step badge helpers
    int countStepBadges() const;

    // Drawing order changes for the selected annotation (#268). Forward and
    // Backward step past the next annotation that overlaps the selection;
    // with none overlapping in that direction they go all the way, as no
    // other position looks different. Step badges keep their numbers: those
    // follow creation order, not drawing order.
    using ZOrderMove = AnnotationZOrderMove;
    // Target index of the selected annotation, or -1 when the move would
    // change nothing (no selection, already at that end) or is refused
    // (erase transaction or gesture in progress).
    int zOrderTargetIndex(ZOrderMove move) const;
    // Records one undoable Reorder command. Repeating the same move on the
    // same annotation extends that command until any other history
    // operation or endModifyCoalescing(). Returns false when nothing moved.
    bool moveSelectedItem(ZOrderMove move);

    // Eraser support: remove items that intersect with the given path
    // Returns the removed items with their original indices (for undo support)
    std::vector<RemovedItem> removeItemsIntersecting(const QPoint &point, int strokeWidth);
    std::vector<RemovedItem> removeItemsIntersecting(const QPoint &from, const QPoint &to,
                                                    int strokeWidth);

    // Guard history while an eraser stroke owns items removed from the layer.
    // New annotations arriving asynchronously are deferred until the
    // transaction is committed or cancelled.
    void beginEraseTransaction();
    // Ends an empty/manual transaction and installs deferred annotations.
    // Returns false if a destructive layer operation invalidated the transaction.
    bool endEraseTransaction();
    // Finalizes a valid eraser gesture as one Remove command. The visible
    // items have already been removed by removeItemsIntersecting().
    bool commitEraseTransaction(std::vector<RemovedItem> items);
    // Restores an in-progress gesture without creating a Remove command, then
    // installs annotations that arrived while the gesture held the history lock.
    bool cancelEraseTransaction(std::vector<RemovedItem> items);
    bool isHistoryLocked() const { return m_eraseTransactionActive; }

    // Restore items removed by an in-progress eraser stroke without creating
    // a history entry. Used when the stroke is cancelled.
    void restoreRemovedItems(std::vector<RemovedItem> items);

    // Visits visible scene items, command-owned annotations, and deferred
    // additions exactly once. Intended for host-wide coordinate/source updates
    // such as PinWindow crop handling.
    void forEachOwnedItem(const std::function<void(AnnotationItem*)>& visitor);
    void forEachOwnedItem(const std::function<void(const AnnotationItem*)>& visitor) const;

    // Selection support for text/emoji annotations
    int hitTestText(const QPoint &pos) const;
    int hitTestEmojiSticker(const QPoint &pos) const;
    int hitTestShape(const QPoint &pos) const;
    int hitTestArrow(const QPoint &pos) const;
    int hitTestPolyline(const QPoint &pos) const;
    void setSelectedIndex(int index);
    // Selection follows the annotation (by id) when other items are added or removed.
    int selectedIndex() const;
    AnnotationItem* selectedItem();
    void clearSelection();
    AnnotationId selectedId() const;             // 0 if none
    AnnotationId idAt(int index) const;          // 0 if out of range
    int indexOfId(AnnotationId id) const;        // -1 if absent

    // Applies `mutate` to the annotation with `id` as one undoable Modify
    // command (#224). Consecutive calls with the same id and non-empty
    // coalesceKey extend the open command instead of pushing a new one; any
    // other history operation, or endModifyCoalescing(), closes it. Returns
    // false and records nothing if the id is unknown, the history is locked
    // by an erase transaction, or mutate returns false (mutate must leave the
    // item unchanged in that case).
    bool modifyItem(AnnotationId id, const QString& coalesceKey,
                    const std::function<bool(AnnotationItem&)>& mutate);
    void endModifyCoalescing();

    // Parts of an annotation a Modify command restores (#224 style, #237 geometry).
    enum ModifyPart : unsigned { ModifyStyle = 1u, ModifyGeometry = 2u };

    // A gesture is one interactive change of an existing annotation (a drag,
    // rotate, scale, endpoint/vertex drag, or text re-edit) recorded as one
    // Modify command (#237). The item is snapshotted at begin; commit records
    // the requested parts if they changed; cancel restores the snapshot.
    // Undo/redo are refused while a gesture is active. A begin while another
    // gesture is active commits that one first (a release that never came),
    // and so does adding an annotation. A text re-edit's gesture (its item is
    // hidden while the inline editor is open) is owned by the editor: it is
    // never committed or replaced from elsewhere.
    bool beginGesture(AnnotationId id);
    bool ensureGesture();   // begins on the selected item unless one is active
    bool commitGesture(unsigned parts);
    void cancelGesture();
    bool isGestureActive() const { return m_gestureId != 0; }
    AnnotationId gestureId() const { return m_gestureId; }
    bool removeSelectedItem();

    // Multi-object selection (#370). A selection holds either one annotation
    // (selectedId()/selectedIndex(), driving the single-object editors) or two
    // or more, held as a set of stable ids. While several are selected,
    // selectedIndex() is -1 so no single-object editor or gizmo engages, and
    // the group operations below apply to all of them in one history step.
    // Only visible annotations with editable geometry are selectable.
    static bool isSelectable(const AnnotationItem& item);
    // Ids of every selected annotation still in the scene, in drawing order.
    std::vector<AnnotationId> selectedIds() const;
    // Scene order, valid until the next structural change.
    std::vector<int> selectedIndices() const;
    int selectionCount() const { return static_cast<int>(selectedIds().size()); }
    bool isMultiSelection() const { return selectionCount() > 1; }
    bool isSelected(AnnotationId id) const;
    // Replaces the selection. Unknown or unselectable ids are dropped; one id
    // left makes it an ordinary single selection.
    void setSelectedIds(const std::vector<AnnotationId>& ids);
    // Adds the id to the selection, or removes it when already selected.
    void toggleSelected(AnnotationId id);
    void selectAll();
    // Topmost selectable annotation at pos, or -1.
    int hitTestSelectable(const QPoint& pos) const;
    // Selectable annotations whose bounds intersect rect, in drawing order.
    std::vector<AnnotationId> selectableIdsIntersecting(const QRect& rect) const;
    // Bounds of every selected annotation together; empty with no selection.
    QRect selectionBoundingRect() const;

    // A group gesture drags every selected annotation (#370). Positions are
    // recomputed from the snapshots taken at begin plus the total offset, so
    // no per-frame rounding accumulates. Commit records one Modify command for
    // the annotations that moved (none: no command, redo history kept);
    // cancel restores them all. Undo/redo are refused while it is active.
    bool beginGroupGesture();
    bool updateGroupGesture(const QPointF& totalOffset);
    bool commitGroupGesture();
    void cancelGroupGesture();
    bool isGroupGestureActive() const { return !m_groupSnapshots.empty(); }
    // A single-object or a group gesture: history must not move under either.
    bool isAnyGestureActive() const { return isGestureActive() || isGroupGestureActive(); }
    // Moves every selected annotation by delta as one Modify command.
    // Repeated calls with the same non-empty coalesceKey and selection extend
    // that command (keyboard nudges) until another history operation or
    // endModifyCoalescing().
    bool translateSelectedItems(const QPointF& delta, const QString& coalesceKey);
    // Applies mutate to each selected annotation as one Modify (style)
    // command. Every target is checked before any is changed; mutate returns
    // false for an annotation it leaves unchanged (unsupported property or
    // same value), and only changed annotations are recorded. Coalesces like
    // modifyItem() for the same key and selection.
    bool modifySelectedItems(const QString& coalesceKey,
                             const std::function<bool(AnnotationItem&)>& mutate);
    // Removes every selected annotation (one or more) as one Remove command.
    bool removeSelectedItems();

    bool hasArrowDependents(const AnnotationItem* item) const {
        return item && m_bindingDependents.contains(item->persistentId());
    }
    ArrowBinding bindingAt(const QPointF& pos, qreal viewScale = 1.0) const;
    void editArrowEndpoint(ArrowAnnotation& arrow, bool end, const QPoint& pos, qreal viewScale = 1.0);
    void clearBindingHint();
    void drawBindingHint(QPainter& painter) const;
    QRect bindingHintBounds() const;
    QRect bindingDirtyBounds() const { return m_hasDirtyRect ? m_dirtyRect : QRect(); }

    // Cache management for rendering optimization
    void invalidateCache();
    void drawCached(QPainter &painter,
                    const QSize &canvasSize,
                    qreal devicePixelRatio = 1.0,
                    const QPoint& origin = QPoint()) const;

    // Dirty region optimization for dragging operations
    // Instead of invalidating the entire cache during drag, mark only affected regions
    void markDirtyRect(const QRect& rect);
    void clearDirtyRect();

    // Draw with dirty region optimization - used during drag operations
    // Draws cached content for non-dirty areas, redraws only dirty region
    void drawWithDirtyRegion(QPainter &painter,
                             const QSize &canvasSize,
                             qreal devicePixelRatio,
                             int excludeIndex = -1,
                             const QPoint& origin = QPoint()) const;

signals:
    void changed();
    void selectionChanged();
    // Undo/redo transferred geometry between a scene item and a stored snapshot.
    void historyGeometrySwapped(quint64 commandState, quint64 itemId);

private:
    void registerBindingItem(AnnotationItem& item, std::size_t order);
    void rebuildBindingIndex();
    std::vector<AnnotationItem*> bindingDragItems(int excludeIndex) const;
    void bindingGeometryChanged(AnnotationItem& item);
    void indexArrow(ArrowAnnotation& arrow);
    void resolveArrow(ArrowAnnotation& arrow);
    void prepareBindingRemoval(RemovedItem& record, AnnotationItem& item);
    void restoreBindings(const std::vector<RemovedItem>& records);
    QHash<QUuid, AnnotationItem*> m_bindingItems;
    QHash<AnnotationItem*, std::size_t> m_bindingOrder;
    QHash<QUuid, QSet<ArrowAnnotation*>> m_bindingDependents;
    QHash<ArrowAnnotation*, QSet<QUuid>> m_arrowTargets;
    QUuid m_bindingHint;
    bool m_updatingBindings = false;
    AnnotationSnapController m_snapController;
    struct SceneItem {
        AnnotationId id = 0;
        std::unique_ptr<AnnotationItem> item;

        AnnotationItem* get() const { return item.get(); }
        AnnotationItem* operator->() const { return item.get(); }
        AnnotationItem& operator*() const { return *item; }
        explicit operator bool() const { return static_cast<bool>(item); }
    };

    enum class HistoryCommandKind {
        Add,
        Remove,
        Modify,  // items[0] holds the other state of the recorded parts of that id
        Reorder  // items[0] {from index, no item, id}; toIndex is where it goes
    };

    struct HistoryCommand {
        HistoryCommandKind kind = HistoryCommandKind::Add;
        std::vector<RemovedItem> items;
        HistoryStateToken beforeState = 0;
        HistoryStateToken afterState = 0;
        std::size_t retainedBytes = 0;
        unsigned parts = 0;   // ModifyPart mask, Modify only
        std::size_t toIndex = 0;   // Reorder only
    };

    void addItemNow(std::unique_ptr<AnnotationItem> item);
    void renumberStepBadges();
    void appendItemToCaches(const AnnotationItem& item);
    AnnotationId allocateAnnotationId();
    HistoryStateToken allocateHistoryState();
    void pushAppliedCommand(HistoryCommand command);
    bool m_blockMosaicRestore = false;
    bool blocksRestore(const HistoryCommand& command) const;
    void notifyGeometrySwap(const HistoryCommand& command);
    bool undoCommand(HistoryCommand& command);
    bool swapModifiedParts(HistoryCommand& command);
    bool moveSceneItem(AnnotationId id, std::size_t toIndex);
    void dropGesture();
    bool gestureIsReEdit() const;
    bool redoCommand(HistoryCommand& command);
    std::size_t calculateCommandRetainedBytes(const HistoryCommand& command) const;
    void refreshCommandRetainedBytes(HistoryCommand& command);
    void visitCommandOwnedItems(
        HistoryCommand& command,
        const std::function<void(AnnotationItem*)>& visitor);
    void adjustHistoryBytes(std::size_t before, std::size_t after);
    void trimHistory(HistoryStateToken protectedState);
    void clearRedoHistory();
    void evictUndoFront();
    void evictRedoFront();
    std::vector<SceneItem>::iterator findSceneItem(AnnotationId id);
    std::vector<SceneItem>::const_iterator findSceneItem(AnnotationId id) const;
    void restoreCommandItems(HistoryCommand& command);
    void removeCommandItems(HistoryCommand& command);
    bool restoreRemovedItemsNow(std::vector<RemovedItem> items);
    bool flushDeferredItems();

    // Authoritative canvas contents. Trimming this container deletes visible and
    // serialized annotations; any future undo limit must use separate history state.
    std::vector<SceneItem> m_items;
    std::vector<HistoryCommand> m_undoStack;
    std::vector<HistoryCommand> m_redoStack;
    AnnotationId m_nextAnnotationId = 1;
    HistoryStateToken m_nextHistoryState = 1;
    HistoryStateToken m_currentHistoryState = 0;
    std::size_t m_historyOwnedBytes = 0;
    std::size_t m_redoOwnedBytes = 0;
    bool m_eraseTransactionActive = false;
    std::vector<std::unique_ptr<AnnotationItem>> m_deferredItems;
    AnnotationId m_selectedId = 0;
    AnnotationId m_openModifyId = 0;
    QString m_openModifyKey;
    AnnotationId m_gestureId = 0;
    std::unique_ptr<AnnotationItem> m_gestureSnapshot;
    // Two or more selected ids (#370); empty for a single or no selection.
    std::vector<AnnotationId> m_multiSelection;
    std::vector<AnnotationId> m_openModifyGroup;
    struct GroupSnapshot {
        AnnotationId id = 0;
        std::unique_ptr<AnnotationItem> item;
        int index = -1;
    };
    std::vector<GroupSnapshot> m_groupSnapshots;
    void dropGroupGesture();
    bool extendsOpenGroupModify(const std::vector<AnnotationId>& ids, const QString& key) const;
    // Records befores (states of changed annotations before the edit) as one
    // Modify command, or merges them into the open coalesced one.
    void recordGroupModify(std::vector<RemovedItem> befores, unsigned parts,
                           const std::vector<AnnotationId>& ids, const QString& coalesceKey);
    bool keepsSelectionAcross(const HistoryCommand& command) const;
    void applyGroupOffset(const std::vector<GroupSnapshot>& from, const QPointF& offset);

    struct CacheKey {
        int physicalWidth = 0;
        int physicalHeight = 0;
        int originX = 0;
        int originY = 0;
        int excludeIndex = -1;
        int devicePixelRatioMilli = 1000;
        qreal pixelPhaseX = 0.0;
        qreal pixelPhaseY = 0.0;

        bool operator<(const CacheKey& other) const
        {
            if (physicalWidth != other.physicalWidth) {
                return physicalWidth < other.physicalWidth;
            }
            if (physicalHeight != other.physicalHeight) {
                return physicalHeight < other.physicalHeight;
            }
            if (originX != other.originX) {
                return originX < other.originX;
            }
            if (originY != other.originY) {
                return originY < other.originY;
            }
            if (excludeIndex != other.excludeIndex) {
                return excludeIndex < other.excludeIndex;
            }
            if (devicePixelRatioMilli != other.devicePixelRatioMilli) {
                return devicePixelRatioMilli < other.devicePixelRatioMilli;
            }
            if (pixelPhaseX != other.pixelPhaseX) {
                return pixelPhaseX < other.pixelPhaseX;
            }
            return pixelPhaseY < other.pixelPhaseY;
        }
    };

    // Completed annotations caches for rendering optimization.
    struct CacheEntry {
        QPixmap pixmap;
        std::uint64_t bytes = 0;
        std::uint64_t lastUsed = 0;
    };
    using CacheMap = std::map<CacheKey, CacheEntry>;
    CacheMap::iterator eraseAnnotationCache(CacheMap::iterator it) const;
    void makeAnnotationCacheRoom(std::uint64_t incomingBytes) const;
    const QPixmap* annotationCache(const CacheKey& key, qreal devicePixelRatio) const;
    void paintCacheContents(QPainter& painter, const QPointF& origin, int excludeIndex) const;
    static CacheKey cacheKeyForPainter(const QPainter& painter, const QSize& canvasSize,
                                      qreal devicePixelRatio, const QPoint& origin, int excludeIndex);
    static QPointF cachePixelPhase(const CacheKey& key, qreal devicePixelRatio);

    mutable CacheMap m_annotationCaches;
    mutable std::uint64_t m_annotationCacheBytes = 0;
    mutable std::uint64_t m_annotationCacheClock = 0;
    std::uint64_t m_revision = 0;

    // Dirty region tracking for drag optimization
    mutable QRect m_dirtyRect;
    mutable bool m_hasDirtyRect = false;
};

#endif // ANNOTATIONLAYER_H
