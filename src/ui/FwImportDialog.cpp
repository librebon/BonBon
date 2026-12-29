#include "FwImportDialog.h"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
const int kCheckColumn = 2;
const int kLayerRole = Qt::UserRole;
const int kObjectRole = Qt::UserRole + 1;

QString pct(double v) { return QStringLiteral("%1%").arg(v, 0, 'f', 1); }
}

FwImportDialog::FwImportDialog(const fwpng::FwImportPreview &preview, QWidget *parent)
    : QDialog(parent), m_preview(preview) {
    setObjectName(QStringLiteral("fwImportDialog"));
    setWindowTitle(tr("Import Fireworks PNG"));
    auto *lay = new QVBoxLayout(this);

    const QString name = m_preview.fileName.isEmpty() ? tr("Fireworks PNG") : QFileInfo(m_preview.fileName).fileName();
    auto *head = new QLabel(tr("%1 — %2 × %3 px, %4 layer(s)")
                                .arg(name).arg(m_preview.width).arg(m_preview.height).arg(m_preview.layers.size()), this);
    head->setObjectName(QStringLiteral("fwImportHeader"));
    lay->addWidget(head);
    auto *hint = new QLabel(tr("Ticked objects are imported as editable objects. Each unticked object is imported as "
                               "its own flattened bitmap inside its original layer, exactly as Fireworks rendered it. "
                               "Accuracy compares against Fireworks' cached object pixels, or against the flattened "
                               "PNG where Fireworks stored none."), this);
    hint->setWordWrap(true);
    lay->addWidget(hint);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("fwImportLayers"));
    m_tree->setColumnCount(3);
    m_tree->setHeaderLabels({tr("Layer / Object"), tr("Accuracy"), tr("Import as Object")});
    m_tree->setSelectionMode(QAbstractItemView::NoSelection);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setRootIsDecorated(true);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tree->header()->setStretchLastSection(false);

    const int n = int(m_preview.layers.size());
    int totalObjects = 0, rows = 0;
    for (const fwpng::FwLayerPreview &L : m_preview.layers) totalObjects += int(L.objectPreviews.size());
    const bool expand = totalObjects <= 30;

    m_syncing = true;
    // top layer first, like the Layers panel
    for (int li = n - 1; li >= 0; --li) {
        const fwpng::FwLayerPreview &L = m_preview.layers[li];
        auto *item = new QTreeWidgetItem(m_tree);
        const int cnt = int(L.objectPreviews.size());
        item->setText(0, cnt > 0 ? tr("%1 (%2 object(s))").arg(L.name).arg(cnt) : L.name);
        QFont f = item->font(0);
        f.setBold(true);
        item->setFont(0, f);
        item->setText(1, pct(L.accuracyPercent));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        if (L.comparedAgainstFlattened)
            item->setToolTip(1, tr("Compared against the flattened Fireworks PNG (some objects have no cached pixels)"));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(kCheckColumn, Qt::Checked);
        item->setData(0, kLayerRole, li);
        item->setData(0, kObjectRole, -1);
        ++rows;
        // top object first, like the Layers panel
        for (int oi = cnt - 1; oi >= 0; --oi) {
            const fwpng::FwObjectPreview &op = L.objectPreviews[oi];
            auto *child = new QTreeWidgetItem(item);
            child->setText(0, op.visible ? op.label : tr("%1 (hidden)").arg(op.label));
            if (!op.visible) {
                // hidden in Fireworks: dim the row so it is clearly not part of the rendered picture
                const QBrush dim(palette().brush(QPalette::Disabled, QPalette::Text));
                child->setForeground(0, dim);
                child->setForeground(1, dim);
                child->setToolTip(0, tr("Hidden in Fireworks: imported as a hidden object"));
            }
            child->setText(1, pct(op.accuracyPercent));
            child->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            if (op.comparedAgainstFlattened)
                child->setToolTip(1, tr("No cached Fireworks pixels: compared against the flattened Fireworks PNG"));
            else if (op.hasCachedPixels)
                child->setToolTip(1, tr("Compared against Fireworks' cached pixels of this object"));
            child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            child->setCheckState(kCheckColumn, Qt::Checked);
            child->setData(0, kLayerRole, li);
            child->setData(0, kObjectRole, oi);
            ++rows;
        }
        item->setExpanded(expand);
    }
    m_syncing = false;
    m_tree->setMinimumSize(460, qBound(160, 40 + rows * 24, 440));
    lay->addWidget(m_tree, 1);
    connect(m_tree, &QTreeWidget::itemChanged, this, &FwImportDialog::onItemChanged);

    m_allFlat = new QCheckBox(tr("Import all objects as &flattened pixels"), this);
    m_allFlat->setObjectName(QStringLiteral("fwImportAllFlattened"));
    m_allFlat->setTristate(true);
    lay->addWidget(m_allFlat);
    connect(m_allFlat, &QCheckBox::clicked, this, [this](bool) {
        // one click toggles every object: all flattened <-> restore the previous choices
        bool allFlat = true;
        for (const QVector<bool> &v : importObjectAsNative()) for (bool b : v) if (b) allFlat = false;
        setAllFlattened(!allFlat);
    });

    auto *bb = new QDialogButtonBox(this);
    QPushButton *imp = bb->addButton(tr("&Import"), QDialogButtonBox::AcceptRole);
    QPushButton *flat = bb->addButton(tr("Import as Flat &Image"), QDialogButtonBox::AcceptRole);
    flat->setObjectName(QStringLiteral("fwImportFlatImage"));
    flat->setToolTip(tr("Open the flattened image stored in the PNG, exactly as a plain PNG (pixel-perfect fallback)"));
    bb->addButton(QDialogButtonBox::Cancel);
    imp->setDefault(true);
    connect(imp, &QPushButton::clicked, this, [this]() { m_flatImage = false; });
    connect(flat, &QPushButton::clicked, this, [this]() { m_flatImage = true; });
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(bb);
    syncAllBox();
}

QTreeWidgetItem *FwImportDialog::layerItem(int layer) const {
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        if (m_tree->topLevelItem(i)->data(0, kLayerRole).toInt() == layer) return m_tree->topLevelItem(i);
    return nullptr;
}

static void updateLayerState(QTreeWidgetItem *layer) {
    const int c = layer->childCount();
    if (c == 0) return;
    int on = 0;
    for (int i = 0; i < c; ++i) if (layer->child(i)->checkState(2) == Qt::Checked) ++on;
    layer->setCheckState(2, on == c ? Qt::Checked : on == 0 ? Qt::Unchecked : Qt::PartiallyChecked);
}

void FwImportDialog::onItemChanged(QTreeWidgetItem *item, int column) {
    if (m_syncing || column != kCheckColumn || !item) return;
    m_syncing = true;
    const int obj = item->data(0, kObjectRole).toInt();
    if (obj < 0) {
        // layer toggled: partially checked counts as "check all"
        const Qt::CheckState st = item->checkState(kCheckColumn) == Qt::Unchecked ? Qt::Unchecked : Qt::Checked;
        item->setCheckState(kCheckColumn, st);
        for (int i = 0; i < item->childCount(); ++i) item->child(i)->setCheckState(kCheckColumn, st);
    } else if (item->parent()) {
        if (item->checkState(kCheckColumn) == Qt::PartiallyChecked) item->setCheckState(kCheckColumn, Qt::Checked);
        updateLayerState(item->parent());
    }
    m_syncing = false;
    syncAllBox();
}

QVector<QVector<bool>> FwImportDialog::importObjectAsNative() const {
    QVector<QVector<bool>> out(m_preview.layers.size());
    for (int li = 0; li < out.size(); ++li) out[li] = QVector<bool>(m_preview.layers[li].objectPreviews.size(), true);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *layer = m_tree->topLevelItem(i);
        const int li = layer->data(0, kLayerRole).toInt();
        if (layer->childCount() == 0) {
            // empty layer: remember its own tick (only matters for the master checkbox state)
            if (li >= 0 && li < out.size()) out[li].append(layer->checkState(kCheckColumn) != Qt::Unchecked);
            continue;
        }
        for (int c = 0; c < layer->childCount(); ++c) {
            QTreeWidgetItem *ch = layer->child(c);
            const int oi = ch->data(0, kObjectRole).toInt();
            if (li >= 0 && li < out.size() && oi >= 0 && oi < out[li].size())
                out[li][oi] = ch->checkState(kCheckColumn) == Qt::Checked;
        }
    }
    return out;
}

QVector<bool> FwImportDialog::importAsObject() const {
    QVector<bool> out(m_preview.layers.size(), true);
    const QVector<QVector<bool>> objs = importObjectAsNative();
    for (int li = 0; li < out.size(); ++li) {
        bool all = true;
        for (bool b : objs[li]) if (!b) all = false;
        out[li] = all;
    }
    return out;
}

void FwImportDialog::setImportObjectAsNative(int layer, int object, bool on) {
    QTreeWidgetItem *li = layerItem(layer);
    if (!li) return;
    for (int c = 0; c < li->childCount(); ++c) {
        QTreeWidgetItem *ch = li->child(c);
        if (ch->data(0, kObjectRole).toInt() == object) { ch->setCheckState(kCheckColumn, on ? Qt::Checked : Qt::Unchecked); break; }
    }
}

void FwImportDialog::setImportAsObject(int layer, bool on) {
    if (QTreeWidgetItem *li = layerItem(layer)) li->setCheckState(kCheckColumn, on ? Qt::Checked : Qt::Unchecked);
}

void FwImportDialog::setTreeChecksEnabled(bool on) {
    m_syncing = true;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *layer = m_tree->topLevelItem(i);
        layer->setFlags(on ? (layer->flags() | Qt::ItemIsEnabled) : (layer->flags() & ~Qt::ItemIsEnabled));
        for (int c = 0; c < layer->childCount(); ++c) {
            QTreeWidgetItem *ch = layer->child(c);
            ch->setFlags(on ? (ch->flags() | Qt::ItemIsEnabled) : (ch->flags() & ~Qt::ItemIsEnabled));
        }
    }
    m_syncing = false;
}

void FwImportDialog::setAllFlattened(bool flattened) {
    if (flattened && !m_allFlattened) m_saved = importObjectAsNative();
    m_syncing = true;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *layer = m_tree->topLevelItem(i);
        const int li = layer->data(0, kLayerRole).toInt();
        if (flattened) {
            layer->setCheckState(kCheckColumn, Qt::Unchecked);
            for (int c = 0; c < layer->childCount(); ++c) layer->child(c)->setCheckState(kCheckColumn, Qt::Unchecked);
        } else if (m_allFlattened) {
            if (layer->childCount() == 0) {
                const bool on = li < m_saved.size() && !m_saved[li].isEmpty() ? m_saved[li][0] : true;
                layer->setCheckState(kCheckColumn, on ? Qt::Checked : Qt::Unchecked);
            }
            for (int c = 0; c < layer->childCount(); ++c) {
                QTreeWidgetItem *ch = layer->child(c);
                const int oi = ch->data(0, kObjectRole).toInt();
                const bool on = li < m_saved.size() && oi < m_saved[li].size() ? m_saved[li][oi] : true;
                ch->setCheckState(kCheckColumn, on ? Qt::Checked : Qt::Unchecked);
            }
            if (layer->childCount() > 0) updateLayerState(layer);
        } else {
            layer->setCheckState(kCheckColumn, Qt::Checked);
            for (int c = 0; c < layer->childCount(); ++c) layer->child(c)->setCheckState(kCheckColumn, Qt::Checked);
        }
    }
    m_syncing = false;
    m_allFlattened = flattened;
    setTreeChecksEnabled(!flattened);
    syncAllBox();
}

void FwImportDialog::syncAllBox() {
    int on = 0, total = 0;
    for (const QVector<bool> &v : importObjectAsNative())
        for (bool b : v) { ++total; if (b) ++on; }
    const QSignalBlocker block(m_allFlat);
    if (on == total) m_allFlat->setCheckState(Qt::Unchecked);
    else if (on == 0) m_allFlat->setCheckState(Qt::Checked);
    else m_allFlat->setCheckState(Qt::PartiallyChecked);
}
