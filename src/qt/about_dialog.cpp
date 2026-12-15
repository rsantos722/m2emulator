#include "about_dialog.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <vector>

namespace m2::qt {
namespace {
const QString repository = QStringLiteral(M2EMU_REPOSITORY);
const QString project_url = QStringLiteral("https://github.com/") + repository;
const QString releases_url = project_url + QStringLiteral("/releases");
const QString latest_api_url = QStringLiteral("https://api.github.com/repos/") + repository + QStringLiteral("/releases/latest");

// "v1.2.3-beta" -> {1, 2, 3}; non-numeric suffixes are ignored.
std::vector<int> ParseVersion(QString text) {
    text = text.trimmed();
    if (text.startsWith('v') || text.startsWith('V')) text.remove(0, 1);
    std::vector<int> parts;
    for (const auto& piece : text.split('.')) {
        int digits = 0;
        while (digits < piece.size() && piece[digits].isDigit()) ++digits;
        if (digits == 0) break;
        parts.push_back(piece.left(digits).toInt());
        if (digits != piece.size()) break;
    }
    return parts;
}

bool IsNewer(const QString& candidate, const QString& current) {
    auto a = ParseVersion(candidate), b = ParseVersion(current);
    if (a.empty()) return false;
    const size_t n = std::max(a.size(), b.size());
    a.resize(n, 0);
    b.resize(n, 0);
    return a > b;
}
}

void ShowAboutDialog(QWidget* parent) {
    const QString version = QStringLiteral(M2EMU_VERSION);

    QDialog dialog(parent);
    dialog.setWindowTitle("About m2emulator");
    auto* layout = new QVBoxLayout(&dialog);

    auto* info = new QLabel(QString(
        "<h2>m2emulator</h2>"
        "<p>3DO M2 / M2X emulator</p>"
        "<p>Version %1</p>"
        "<p><a href=\"%2\">%2</a></p>"
        "<p>GPL-2.0-or-later</p>").arg(version.toHtmlEscaped(), project_url.toHtmlEscaped()));
    info->setTextFormat(Qt::RichText);
    info->setOpenExternalLinks(true);
    info->setTextInteractionFlags(Qt::TextBrowserInteraction);
    layout->addWidget(info);

    auto* status = new QLabel;
    status->setTextFormat(Qt::RichText);
    status->setOpenExternalLinks(true);
    status->setWordWrap(true);
    status->hide();
    layout->addWidget(status);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* check = buttons->addButton("Check for Updates", QDialogButtonBox::ActionRole);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    auto* network = new QNetworkAccessManager(&dialog);
    QObject::connect(check, &QPushButton::clicked, &dialog, [&, network, status, check] {
        check->setEnabled(false);
        status->setText("Checking for updates…");
        status->show();

        QNetworkRequest request{QUrl(latest_api_url)};
        request.setRawHeader("Accept", "application/vnd.github+json");
        request.setHeader(QNetworkRequest::UserAgentHeader, QString("m2emulator/") + version);
        request.setTransferTimeout(10000);
        auto* reply = network->get(request);
        QObject::connect(reply, &QNetworkReply::finished, &dialog, [reply, status, check, version] {
            reply->deleteLater();
            check->setEnabled(true);
            const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (http == 404) {
                status->setText("No releases have been published yet.");
                return;
            }
            if (reply->error() != QNetworkReply::NoError) {
                status->setText("Update check failed: " + reply->errorString().toHtmlEscaped());
                return;
            }
            const auto release = QJsonDocument::fromJson(reply->readAll()).object();
            const QString tag = release.value("tag_name").toString();
            QString url = release.value("html_url").toString();
            if (url.isEmpty()) url = releases_url;
            if (tag.isEmpty()) {
                status->setText("Update check failed: unexpected response from GitHub.");
            } else if (IsNewer(tag, version)) {
                status->setText(QString("<b>Update available:</b> %1 — <a href=\"%2\">download</a>")
                                    .arg(tag.toHtmlEscaped(), url.toHtmlEscaped()));
            } else {
                status->setText(QString("You are up to date (latest release: %1).").arg(tag.toHtmlEscaped()));
            }
        });
    });

    dialog.exec();
}

}
