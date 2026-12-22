#pragma once
#include "core/Document.h"
#include <QRect>
#include <QStringList>
#include <QVector>

// File > Export HTML and Images: slices the document into images and writes an HTML page
// using a table, CSS absolute positioning, or modern CSS Grid, with image maps for hotspots,
// JavaScript for rollovers/swap-image behaviours, per-slice SVG, @2x/@3x AVIF + auto fallback,
// responsive breakpoints, and lazy-loading.
namespace html {
enum class Layout { Table, Css, Grid };

struct Options {
    Layout layout = Layout::Table;
    QString imagesDir = QStringLiteral("images"); // relative to the HTML file; empty = same folder
    QString title;                                 // page title (default: document title)
    bool lazyLoad = false;                         // emit loading="lazy" decoding="async" on <img>
    bool retina2x = false;                         // generate @2x image variants
    bool retina3x = false;                         // generate @3x image variants
    bool avifWithFallback = false;                 // emit AVIF + automatic PNG/JPEG fallback in <picture>
    QVector<int> breakpoints;                      // optional responsive viewport widths (px), e.g. {480, 768, 1200}
    QString sizes;                                 // sizes attribute for responsive srcset (default "100vw")
};

// One rectangular region of the sliced page: a user slice or an automatic filler slice.
struct Region {
    QRect rect;
    int row = 0, col = 0, rowSpan = 1, colSpan = 1; // grid position (table / CSS Grid layout)
    int slice = -1;                                 // index into Plan::slices or -1 for auto
    QString name;                                   // image base name
};

struct Plan {
    QVector<const VObject *> slices;   // accepted (non-overlapping) slices
    QVector<int> xs, ys;               // grid lines
    QVector<Region> regions;           // covers the canvas exactly once
    QStringList warnings;
};

Plan plan(const Document &doc, const QString &baseName);
// Automatic fallback format picker for AVIF <picture> sets:
// returns Fmt::PNG when the image has transparency or crisp/low-colour UI graphics, else Fmt::JPEG.
Fmt chooseFallbackFormat(const QImage &img);
// v0.3.0: File > Export > Slices: every visible slice (overlapping ones included) as its own image
// (including SVG when a slice's format is Fmt::SVG), named after the slice.
bool exportSlices(const Document &doc, const QString &dir, QString *err = nullptr, QStringList *writtenFiles = nullptr);
// v0.3.0: File > Export > Image Map: one image of the whole canvas plus an HTML page with a client-side
// <map>: an <area> per hotspot (rect / circle / poly) and per linked slice, with href / alt / target.
bool exportImageMap(const Document &doc, const QString &htmlPath, const Options &o, QString *err = nullptr,
                    QStringList *writtenFiles = nullptr);
// The <area> element for a hotspot or slice, coordinates relative to origin.
QString areaTag(const VObject &h, const QPointF &origin = {});
// warnings (optional): the plan's warnings, e.g. overlapping slices that were left out.
bool exportHtml(const Document &doc, const QString &htmlPath, const Options &o, QString *err = nullptr,
                QStringList *writtenFiles = nullptr, QStringList *warnings = nullptr);
}
