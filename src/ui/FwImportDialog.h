#pragma once
#include "io/FireworksPngIO.h"
#include <QDialog>
#include <QVector>

class QCheckBox;
class QTreeWidget;
class QTreeWidgetItem;

// Fireworks PNG import options: a tree with one top-level item per layer and one child per
// Frame 1 object, each showing its pixel accuracy and an "Import as Object" tick box
// (unticked = the object becomes its own flattened bitmap inside its original layer).
class FwImportDialog : public QDialog {
    Q_OBJECT
public:
    FwImportDialog(const fwpng::FwImportPreview &preview, QWidget *parent = nullptr);

    // Per layer (bottom layer first, same order as preview.layers): true = every object imported as object.
    QVector<bool> importAsObject() const;
    void setImportAsObject(int layer, bool on);
    // Per object: [layer][object], bottom first, same order as preview.layers[layer].objectPreviews.
    QVector<QVector<bool>> importObjectAsNative() const;
    void setImportObjectAsNative(int layer, int object, bool on);
    void setAllFlattened(bool flattened);
    // True when the dialog was accepted with "Import as Flat Image": open the PNG's flattened
    // IDAT image as one bitmap instead of the Fireworks objects.
    bool importAsFlatImage() const { return m_flatImage; }

    QTreeWidget *tree() const { return m_tree; }
    QCheckBox *allFlattenedBox() const { return m_allFlat; }

private:
    void onItemChanged(QTreeWidgetItem *item, int column);
    void syncAllBox();
    void setTreeChecksEnabled(bool on);
    QTreeWidgetItem *layerItem(int layer) const;

    fwpng::FwImportPreview m_preview;
    QTreeWidget *m_tree = nullptr;
    QCheckBox *m_allFlat = nullptr;
    bool m_syncing = false;
    bool m_allFlattened = false;
    bool m_flatImage = false;
    QVector<QVector<bool>> m_saved;   // choices before "import all objects as flattened pixels"
};
