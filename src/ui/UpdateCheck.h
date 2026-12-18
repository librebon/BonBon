#pragma once
// Help > Check for Updates: pure helpers for reading the latest release from GitHub's redirect.
// Nothing here touches the network, so it is cheap to link and easy to test.
#include <QString>
#include <QUrl>
#include <QVersionNumber>

namespace updates {

// The page whose redirect names the newest release: GitHub answers 302 with
// "Location: https://github.com/<owner>/<repo>/releases/tag/<tag>" (no API rate limit).
inline QUrl latestReleaseUrl() { return QUrl(QStringLiteral("https://github.com/librebon/BonBon/releases/latest")); }

struct LatestRelease {
    QUrl page;              // exact release page to open in the browser
    QVersionNumber version; // parsed from the tag
    QString tag;
    bool valid = false;
};

// Version in a release tag: "v0.3.41", "0.3.41" and this repo's "bonbon-0.3.41" (optionally with a
// suffix such as "bonbon-0.3.37-Linux"). Returns a null version when there is no numeric version.
QVersionNumber versionFromTag(const QString &tag);

// Reads the Location header of the 302 from latestReleaseUrl(). `location` may be absolute or
// relative. Invalid when the redirect is not a /releases/tag/<tag> page (e.g. a repo without
// releases redirects to /releases) or the tag has no version.
LatestRelease parseLatestRedirect(const QUrl &requestUrl, const QString &location);

// True when `latest` is strictly newer than `current`.
bool isNewer(const QVersionNumber &latest, const QVersionNumber &current);

} // namespace updates
