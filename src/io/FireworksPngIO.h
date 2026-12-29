#pragma once
#include "core/Document.h"
#include <QByteArray>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

// Macromedia Fireworks PNG import (Fireworks MX 2004 "mkTS" object tree + "mkBT" bitmap tiles).
// A Fireworks PNG stores the flattened picture in IDAT and the editable document in private
// chunks. Each layer (and each object) can be imported either as native editable objects or as
// the original Fireworks pixels.
namespace fwpng {

// One Frame 1 object of a layer, with its own pixel comparison.
struct FwObjectPreview {
    QString label;                // friendly name: object name, or type (+ text snippet for text)
    QString kind;                 // "Text", "Bitmap", "Rectangle", "Path", "Group", "Slice", "Hotspot", ...
    bool hasCachedPixels = false; // Fireworks embedded mkBT pixels for this object
    bool hasNative = false;       // a native Bonbon object was constructed
    VObject native;               // bounds recomputed with Bonbon's conventions
    QImage cachedPixels;          // straight ARGB32 Fireworks pixels (hasCachedPixels)
    QPoint cachedPos;             // canvas position of cachedPixels
    double accuracyPercent = 100; // 0..100, always a real pixel comparison against Fireworks pixels
    bool comparedAgainstFlattened = false; // scored against the flattened IDAT image (no mkBT pixels)
    bool rendered = true;         // false for objects that never become pixels (slices / hotspots)
    bool visible = true;          // the object's own Fireworks visibility (VIS); hidden objects are imported hidden
    bool cachedPixelsPreEffect = false; // bitmap whose cached mkBT pixels do not include its Live Effects
};

struct FwLayerPreview {
    QString name;
    bool visible = true;
    bool locked = false;
    bool web = false;             // the Fireworks Web Layer (slices / hotspots)
    int objectCount = 0;          // Fireworks objects found on the layer
    QVector<VObject> objects;     // native Bonbon objects, bottom first (ids unassigned), frame 1
    QVector<QVector<VObject>> laterFrames; // native objects of frames 2.. (bottom first)
    QVector<FwObjectPreview> objectPreviews; // Frame 1 objects, bottom first (same order as objects)
    QImage original;              // canvas-sized ARGB32_Premultiplied: Fireworks' rendered pixels of this layer
    QImage native;                // canvas-sized ARGB32_Premultiplied: Bonbon's render of `objects`
    double accuracyPercent = 100; // 0..100, original vs native (or vs the flattened IDAT when uncached objects exist)
    bool comparedAgainstFlattened = false;
    bool empty = false;           // no objects / no pixels
    QStringList notes;
};

struct FwImportPreview {
    bool ok = false;
    QString error;
    QString fileName;
    int width = 0, height = 0;
    QColor canvasColor = Qt::white;
    double dpi = 72;
    QVector<FwLayerPreview> layers;   // bottom layer first
    int frameCount = 1;
    QImage flattened;                 // the PNG's own IDAT image (canvas-sized)
    QStringList notes;
};

// True when the PNG carries Fireworks private chunks and an mkTS object tree.
bool isFireworksPng(const QByteArray &png);

// Parse and score. ok == false (with error) when the editable data is missing or malformed.
FwImportPreview previewFireworksPng(const QByteArray &png, const QString &fileName = QString());

// Build the document. importAsObject[i] applies to layers[i]; missing entries mean true.
// true: the layer gets its native objects; false: every object of the layer becomes its own
// flattened bitmap inside its original Fireworks layer (see below).
Document *buildDocument(const FwImportPreview &preview, const QVector<bool> &importAsObject);

// Per-object choices: importObjectAsNative[layer][object] follows layers[layer].objectPreviews
// (bottom first). Each unticked object becomes its own flattened bitmap (its cached Fireworks
// pixels, or Bonbon's render when Fireworks stored none) inside its original Fireworks layer,
// together with the ticked native objects, in exact z-order. Each Fireworks layer becomes one layer.
// Empty layers stay empty named layers; Web Layer slices / hotspots stay web objects.
// Missing entries mean true.
Document *buildDocument(const FwImportPreview &preview, const QVector<QVector<bool>> &importObjectAsNative);

// Pixel accuracy (0..100) between two same-sized images over the union of non-transparent pixels.
double imageAccuracy(const QImage &a, const QImage &b);

} // namespace fwpng
