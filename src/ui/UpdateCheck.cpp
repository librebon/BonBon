#include "UpdateCheck.h"
#include <QRegularExpression>
#include <QUrlQuery>

namespace updates {

QVersionNumber versionFromTag(const QString &tag) {
    // First run of digits (optionally "v"-prefixed) with dotted numeric parts; ignore any name
    // prefix ("bonbon-") and any suffix after the numbers.
    static const QRegularExpression re(QStringLiteral(R"((?:^|[^0-9A-Za-z])v?(\d+(?:\.\d+)*))"));
    const auto m = re.match(tag.trimmed());
    if (!m.hasMatch()) return {};
    return QVersionNumber::fromString(m.captured(1));
}

LatestRelease parseLatestRedirect(const QUrl &requestUrl, const QString &location) {
    LatestRelease r;
    const QString loc = location.trimmed();
    if (loc.isEmpty()) return r;
    const QUrl u = requestUrl.resolved(QUrl(loc));
    if (!u.isValid() || u.scheme() != QLatin1String("https")) return r;
    const QString path = u.path();
    const QString marker = QStringLiteral("/releases/tag/");
    const qsizetype at = path.indexOf(marker);
    if (at < 0) return r;
    QString tag = path.mid(at + marker.size());
    while (tag.endsWith(QLatin1Char('/'))) tag.chop(1);
    tag = QUrl::fromPercentEncoding(tag.toUtf8());
    if (tag.isEmpty() || tag.contains(QLatin1Char('/'))) return r;
    const QVersionNumber v = versionFromTag(tag);
    if (v.isNull()) return r;
    QUrl page = u;
    page.setQuery(QString());
    page.setFragment(QString());
    r.page = page;
    r.version = v;
    r.tag = tag;
    r.valid = true;
    return r;
}

bool isNewer(const QVersionNumber &latest, const QVersionNumber &current) {
    return !latest.isNull() && QVersionNumber::compare(latest, current) > 0;
}

} // namespace updates
