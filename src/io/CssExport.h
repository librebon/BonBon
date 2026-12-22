#pragma once
#include "core/Document.h"
#include <QString>
#include <QStringList>
#include <QVector>

namespace cssexport {

// Format a QColor as hex (#rrggbb) when opaque or rgba(r, g, b, a) when translucent.
QString cssColor(const QColor &c);
// CSS mix-blend-mode keyword, or empty string for Normal / unsupported custom modes.
QString cssBlendMode(BlendMode m);

// Copy as CSS: CSS declarations for one object or a selection of objects.
QString cssForObject(const VObject &o, bool includePosition = false);
QString cssForSelection(const QVector<const VObject *> &objs);
QString cssForSelection(const QVector<VObject *> &objs);

// Export CSS Variables (:root custom properties for swatches/colours, fonts, and shadows).
struct CssVarsOptions {
    bool includeColors = true;
    bool includeFonts = true;
    bool includeShadows = true;
    bool includeCustomPalette = true;
    QString prefix; // optional prefix after "--" (e.g. "brand-" -> --brand-color-1)
};
QString cssVariables(const Document &doc, int frame = -1, const CssVarsOptions &o = {});
bool exportCssVariables(const Document &doc, const QString &cssPath, int frame = -1,
                        const CssVarsOptions &o = {}, QString *err = nullptr);

// Single-file HTML/CSS Canvas export: one self-contained .html file with inline <style>,
// positioned <div> elements for rects/ellipses/lines/text (with per-run <span>s for TextRuns),
// inline <svg> for complex vector paths/AutoShapes/text-on-path, and base64 data-URI <img>
// for bitmaps and pixel-only effects.
struct CanvasHtmlOptions {
    QString title;
    bool includeCssVariables = true;
    bool centerCanvas = true;
};
QString canvasToHtml(const Document &doc, int frame = -1, const CanvasHtmlOptions &o = {});
bool exportCanvasHtml(const Document &doc, const QString &htmlPath, int frame = -1,
                      const CanvasHtmlOptions &o = {}, QString *err = nullptr);


// CSS Sprite Sheets: bin-pack visible slices into one atlas (optionally @2x) + .css rules.
struct SpriteOptions {
    Fmt format = Fmt::PNG;
    int quality = 85;
    int padding = 2;                               // px between packed sprites
    bool retina2x = false;                         // also write @2x atlas + @media rule
    QString classPrefix = QStringLiteral("sprite-");
    QString imageBaseName;                         // empty -> derived from cssPath base name
};

struct SpriteEntry {
    QString name;
    QString className;
    QRect srcRect;
    QPoint dstPos;
};

struct SpriteResult {
    QSize atlasSize;
    QVector<SpriteEntry> entries;
    QStringList writtenFiles;
    QString css;
};

bool exportSpriteSheet(const Document &doc, const QString &cssPath, int frame = -1,
                       const SpriteOptions &o = {}, SpriteResult *res = nullptr, QString *err = nullptr);

// Social Share Image Presets (Open Graph / Twitter / X cards) + <meta> tag generator.
struct SocialPreset {
    const char *name;
    int width;
    int height;
    const char *twitterCard;
};

const QVector<SocialPreset> &socialPresets();

struct SocialMetaOptions {
    QString title;
    QString description;
    QString imageUrl;
    QString pageUrl;
    QString ogType = QStringLiteral("website");
    QString twitterCard = QStringLiteral("summary_large_image");
    int width = 1200;
    int height = 630;
};

QString socialMetaSnippet(const SocialMetaOptions &o);
bool exportSocialShareImage(const Document &doc, int frame, const QString &imagePath,
                            int targetW, int targetH, const ExportOptions &eo,
                            const SocialMetaOptions &meta, QString *snippetOut = nullptr,
                            QString *err = nullptr);

} // namespace cssexport
