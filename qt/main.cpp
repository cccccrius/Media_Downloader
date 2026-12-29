#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <functional>

struct ProxySettings {
    bool enabled = false;
    QString url = "socks5h://172.16.120.20:42946";
    QString username;
    QString password;

    QString effectiveUrl() const {
        if (!enabled || url.trimmed().isEmpty()) return {};
        QUrl u(url.trimmed());
        if (!u.isValid() || u.scheme().isEmpty()) return url.trimmed();
        if (!username.trimmed().isEmpty()) {
            u.setUserName(username.trimmed());
            if (!password.isEmpty()) u.setPassword(password);
        }
        return u.toString(QUrl::FullyEncoded);
    }
};

class ProxyDialog : public QDialog {
    Q_OBJECT
public:
    explicit ProxyDialog(const ProxySettings &current, QWidget *parent = nullptr)
        : QDialog(parent) {
        setWindowTitle("Paramètres Proxy");
        setModal(true);
        resize(440, 220);

        auto *layout = new QVBoxLayout(this);
        enableCheck_ = new QCheckBox("Activer le proxy pour yt-dlp et les téléchargements d'outils", this);
        enableCheck_->setChecked(current.enabled);
        layout->addWidget(enableCheck_);

        auto *form = new QFormLayout();
        urlEdit_ = new QLineEdit(current.url, this);
        urlEdit_->setPlaceholderText("socks5h://172.16.120.20:42946");
        userEdit_ = new QLineEdit(current.username, this);
        userEdit_->setPlaceholderText("(optionnel)");
        passEdit_ = new QLineEdit(current.password, this);
        passEdit_->setEchoMode(QLineEdit::Password);
        passEdit_->setPlaceholderText("(optionnel)");

        form->addRow("URL du proxy :", urlEdit_);
        form->addRow("Identifiant :", userEdit_);
        form->addRow("Mot de passe :", passEdit_);
        layout->addLayout(form);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
    }

    ProxySettings resultSettings() const {
        ProxySettings s;
        s.enabled = enableCheck_->isChecked();
        s.url = urlEdit_->text().trimmed();
        if (s.url.isEmpty()) s.url = "socks5h://172.16.120.20:42946";
        s.username = userEdit_->text();
        s.password = passEdit_->text();
        return s;
    }

private:
    QCheckBox *enableCheck_ = nullptr;
    QLineEdit *urlEdit_ = nullptr;
    QLineEdit *userEdit_ = nullptr;
    QLineEdit *passEdit_ = nullptr;
};

class MediasDownloaderWindow : public QWidget {
    Q_OBJECT

public:
    explicit MediasDownloaderWindow(QWidget *parent = nullptr) : QWidget(parent) {
        appDir_ = QCoreApplication::applicationDirPath();
        libDir_ = QDir(appDir_).filePath("lib");
        mediasDir_ = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (mediasDir_.isEmpty()) {
            mediasDir_ = QDir(QDir::homePath()).filePath("Downloads");
        }

        netManager_ = new QNetworkAccessManager(this);
        qputenv("PATH", (libDir_ + ":" + QString::fromLocal8Bit(qgetenv("PATH"))).toLocal8Bit());

        loadProxySettings();
        applyNetworkProxy();
        setupUi();
        checkTools();
    }

private:
    QString appDir_;
    QString libDir_;
    QString mediasDir_;
    ProxySettings proxy_;

    QNetworkAccessManager *netManager_ = nullptr;
    bool isBusy_ = false;

    QLineEdit *urlInput_ = nullptr;
    QComboBox *formatCombo_ = nullptr;
    QPushButton *checkUrlBtn_ = nullptr;
    QPushButton *installToolsBtn_ = nullptr;
    QPushButton *checkToolsBtn_ = nullptr;
    QPushButton *shortcutBtn_ = nullptr;
    QPushButton *proxyBtn_ = nullptr;
    QPushButton *aboutBtn_ = nullptr;
    QPushButton *downloadBtn_ = nullptr;
    QProgressBar *progressBar_ = nullptr;
    QPlainTextEdit *logView_ = nullptr;

    void loadProxySettings() {
        QSettings settings("Crius", "medias_downloader");
        proxy_.enabled = settings.value("proxy/enabled", false).toBool();
        proxy_.url = settings.value("proxy/url", "socks5h://172.16.120.20:42946").toString();
        if (proxy_.url.trimmed().isEmpty()) {
            proxy_.url = "socks5h://172.16.120.20:42946";
        }
        proxy_.username = settings.value("proxy/username", "").toString();
        proxy_.password = settings.value("proxy/password", "").toString();
    }

    void saveProxySettings() {
        QSettings settings("Crius", "medias_downloader");
        settings.setValue("proxy/enabled", proxy_.enabled);
        settings.setValue("proxy/url", proxy_.url);
        settings.setValue("proxy/username", proxy_.username);
        settings.setValue("proxy/password", proxy_.password);
    }

    void applyNetworkProxy() {
        const QString eff = proxy_.effectiveUrl();
        if (eff.isEmpty()) {
            netManager_->setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
            return;
        }
        QString norm = eff;
        if (norm.startsWith("socks5h://", Qt::CaseInsensitive)) {
            norm.replace(0, 10, "socks5://");
        } else if (norm.startsWith("socks4a://", Qt::CaseInsensitive)) {
            norm.replace(0, 10, "socks4://");
        }
        QUrl u(norm);
        QNetworkProxy np;
        if (u.scheme().startsWith("socks", Qt::CaseInsensitive)) {
            np.setType(QNetworkProxy::Socks5Proxy);
        } else {
            np.setType(QNetworkProxy::HttpProxy);
        }
        np.setHostName(u.host());
        np.setPort(static_cast<quint16>(u.port(1080)));
        if (!u.userName().isEmpty()) np.setUser(u.userName());
        if (!u.password().isEmpty()) np.setPassword(u.password());
        netManager_->setProxy(np);
    }

    QStringList ytdlpBaseArgs() const {
        QStringList args;
        const QString eff = proxy_.effectiveUrl();
        if (!eff.isEmpty()) {
            args << "--proxy" << eff;
        }
        const QString denoBin = QDir(libDir_).filePath("deno");
        if (QFileInfo(denoBin).isExecutable()) {
            args << "--js-runtimes" << ("deno:" + denoBin);
        }
        return args;
    }

    void updateProxyButtonStyle() {
        if (!proxyBtn_) return;
        if (proxy_.enabled) {
            proxyBtn_->setText("Proxy (ON)");
            proxyBtn_->setStyleSheet("QPushButton { background-color: #2ea043; color: white; font-weight: bold; }");
        } else {
            proxyBtn_->setText("Proxy");
            proxyBtn_->setStyleSheet("");
        }
    }

    void setupUi() {
        setWindowTitle("Medias Downloader (Qt6)");
        setWindowIcon(QIcon(":/icon.png"));
        resize(720, 500);

        auto *mainLayout = new QVBoxLayout(this);
        mainLayout->setContentsMargins(14, 14, 14, 14);
        mainLayout->setSpacing(10);

        // En-tête : logo + titre uniquement
        auto *headerLayout = new QHBoxLayout();
        auto *logoLabel = new QLabel(this);
        logoLabel->setPixmap(QIcon(":/icon.png").pixmap(32, 32));
        auto *titleLabel = new QLabel("<b>Medias Downloader</b> — yt-dlp & FFmpeg (AV1 + Opus)", this);
        headerLayout->addWidget(logoLabel);
        headerLayout->addWidget(titleLabel);
        headerLayout->addStretch();
        mainLayout->addLayout(headerLayout);

        // URL
        mainLayout->addWidget(new QLabel("URL du média :", this));
        auto *urlLayout = new QHBoxLayout();
        urlInput_ = new QLineEdit(this);
        urlInput_->setPlaceholderText("https://www.youtube.com/watch?v=...");
        checkUrlBtn_ = new QPushButton("Check URL", this);
        connect(checkUrlBtn_, &QPushButton::clicked, this, &MediasDownloaderWindow::checkUrlFormats);
        connect(urlInput_, &QLineEdit::textChanged, this, [this]() {
            if (formatCombo_->count() > 2) resetDefaultFormats();
        });
        urlLayout->addWidget(urlInput_, 1);
        urlLayout->addWidget(checkUrlBtn_);
        mainLayout->addLayout(urlLayout);

        // Format
        mainLayout->addWidget(new QLabel("Format / Qualité :", this));
        formatCombo_ = new QComboBox(this);
        resetDefaultFormats();
        mainLayout->addWidget(formatCombo_);

        // Barre d'outils redescendue : Install tools | Check tools | Shortcut | Proxy | À propos
        auto *toolsLayout = new QHBoxLayout();
        installToolsBtn_ = new QPushButton("Install tools", this);
        installToolsBtn_->setToolTip("Télécharger et installer FFmpeg, Deno et yt-dlp dans ./lib");
        checkToolsBtn_ = new QPushButton("Check tools", this);
        shortcutBtn_ = new QPushButton("Shortcut", this);
        shortcutBtn_->setToolTip("Créer le lanceur .desktop et installer l'icône dans le menu d'applications");
        proxyBtn_ = new QPushButton("Proxy", this);
        proxyBtn_->setToolTip("Configurer le proxy réseau");
        aboutBtn_ = new QPushButton("À propos", this);

        updateProxyButtonStyle();

        connect(installToolsBtn_, &QPushButton::clicked, this, &MediasDownloaderWindow::installAllTools);
        connect(checkToolsBtn_, &QPushButton::clicked, this, &MediasDownloaderWindow::checkTools);
        connect(shortcutBtn_, &QPushButton::clicked, this, &MediasDownloaderWindow::createDesktopEntry);
        connect(proxyBtn_, &QPushButton::clicked, this, &MediasDownloaderWindow::openProxyDialog);
        connect(aboutBtn_, &QPushButton::clicked, this, &MediasDownloaderWindow::showAboutDialog);

        toolsLayout->addWidget(installToolsBtn_);
        toolsLayout->addWidget(checkToolsBtn_);
        toolsLayout->addWidget(shortcutBtn_);
        toolsLayout->addWidget(proxyBtn_);
        toolsLayout->addWidget(aboutBtn_);
        mainLayout->addLayout(toolsLayout);

        // Barre de progression
        progressBar_ = new QProgressBar(this);
        progressBar_->setRange(0, 100);
        progressBar_->setValue(0);
        progressBar_->setFormat("Prêt");
        mainLayout->addWidget(progressBar_);

        // Journaux
        logView_ = new QPlainTextEdit(this);
        logView_->setReadOnly(true);
        logView_->setFont(QFont("Monospace", 9));
        mainLayout->addWidget(logView_, 1);

        // Télécharger
        downloadBtn_ = new QPushButton("Télécharger média", this);
        downloadBtn_->setMinimumHeight(40);
        downloadBtn_->setStyleSheet("QPushButton { background-color: #e62117; color: white; font-weight: bold; font-size: 13px; border-radius: 5px; } QPushButton:disabled { background-color: #666; }");
        connect(downloadBtn_, &QPushButton::clicked, this, &MediasDownloaderWindow::downloadMedia);
        mainLayout->addWidget(downloadBtn_);
    }

    void resetDefaultFormats() {
        formatCombo_->clear();
        formatCombo_->addItem(
            "Vidéo (Auto : AV1 + Opus ou meilleure disponible)",
            "video:bv*[vcodec^=av01][format_id!*=sr]+ba[acodec=opus]/bv*[vcodec^=av01][format_id!*=sr]+ba/bv*+ba/b"
        );
        formatCombo_->addItem("Audio seul (Opus)", "audio:ba[acodec=opus]/ba/b");
    }

    void appendLog(const QString &text) {
        logView_->appendPlainText(text.trimmed());
    }

    void setBusy(bool busy, const QString &label = "Prêt") {
        isBusy_ = busy;
        checkUrlBtn_->setEnabled(!busy);
        installToolsBtn_->setEnabled(!busy);
        checkToolsBtn_->setEnabled(!busy);
        shortcutBtn_->setEnabled(!busy);
        proxyBtn_->setEnabled(!busy);
        downloadBtn_->setEnabled(!busy);
        if (!busy) {
            progressBar_->setRange(0, 100);
            progressBar_->setValue(0);
            progressBar_->setFormat(label);
        } else {
            progressBar_->setFormat(label);
        }
    }

    void openProxyDialog() {
        ProxyDialog dlg(proxy_, this);
        if (dlg.exec() == QDialog::Accepted) {
            proxy_ = dlg.resultSettings();
            saveProxySettings();
            applyNetworkProxy();
            updateProxyButtonStyle();
            if (proxy_.enabled) {
                appendLog("[PROXY] Activé : " + proxy_.url);
            } else {
                appendLog("[PROXY] Désactivé.");
            }
        }
    }

    void createDesktopEntry() {
        const QString dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        const QString appsDir = QDir(dataHome).filePath("applications");
        const QString iconsDir = QDir(dataHome).filePath("icons/hicolor/256x256/apps");
        QDir().mkpath(appsDir);
        QDir().mkpath(iconsDir);

        const QString iconDest = QDir(iconsDir).filePath("medias_downloader_qt.png");
        QFile resIcon(":/icon.png");
        if (resIcon.open(QIODevice::ReadOnly)) {
            QFile outIcon(iconDest);
            if (outIcon.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                outIcon.write(resIcon.readAll());
                outIcon.close();
            }
            resIcon.close();
        }

        const QString exePath = QCoreApplication::applicationFilePath();
        const QString desktopPath = QDir(appsDir).filePath("medias_downloader_qt.desktop");
        QFile df(desktopPath);
        if (df.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            QString content =
                "[Desktop Entry]\n"
                "Version=1.0\n"
                "Type=Application\n"
                "Name=Medias Downloader (Qt6)\n"
                "Comment=Télécharge les vidéos (AV1 + Opus) et audios (Opus) via yt-dlp et ffmpeg\n"
                "Exec=\"" + exePath + "\"\n"
                "Icon=" + iconDest + "\n"
                "Terminal=false\n"
                "Categories=AudioVideo;Network;\n"
                "StartupWMClass=medias_downloader_qt\n";
            df.write(content.toUtf8());
            df.close();
            QFile::setPermissions(desktopPath,
                QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                QFileDevice::ReadGroup | QFileDevice::ReadOther);
            appendLog("[OK] Icône installée : " + iconDest);
            appendLog("[OK] Raccourci créé : " + desktopPath);
        } else {
            appendLog("[ERREUR] Impossible d'écrire " + desktopPath);
        }
    }

    void showAboutDialog() {
        QMessageBox::information(
            this,
            "À propos de Medias Downloader",
            "<b>Medias Downloader v1.2 (Qt6)</b><br><br>"
            "Designed by Crius - coded by Gemini<br>"
            "Licence : GPL-3.0-or-later<br>"
            "Contact : lucky.asp.fuoc@mask.me"
        );
    }

    void checkTools() {
        QDir().mkpath(libDir_);
        appendLog("Dossier de téléchargement : " + mediasDir_);
        appendLog("Proxy : " + (proxy_.enabled ? proxy_.url : QString("Désactivé")));
        appendLog("--- Vérification du sous-dossier lib ---");

        struct ToolCheck { QString name; QString flag; bool required; };
        const QList<ToolCheck> tools = {
            {"ffmpeg", "-version", true},
            {"deno", "--version", true},
            {"yt-dlp", "--version", true}
        };
        bool allOk = true;

        for (const auto &t : tools) {
            const QString binPath = QDir(libDir_).filePath(t.name);
            QFileInfo info(binPath);
            if (info.exists() && info.isFile() && info.isExecutable()) {
                QProcess proc;
                proc.start(binPath, {t.flag});
                if (proc.waitForFinished(3000)) {
                    const QString firstLine = QString::fromUtf8(proc.readAllStandardOutput()).section('\n', 0, 0).trimmed();
                    appendLog(QString("[OK] %1 -> %2").arg(t.name, firstLine.isEmpty() ? "OK" : firstLine));
                } else {
                    appendLog(QString("[OK] %1 présent").arg(t.name));
                }
            } else {
                appendLog(QString("[MANQUANT] %1 introuvable dans %2").arg(t.name, libDir_));
                if (t.required) allOk = false;
            }
        }
        appendLog(allOk ? "Statut : Prêt pour le téléchargement." : "Statut : Cliquez sur Install tools.");
    }

    void fetchGithubAssetUrl(const QString &apiUrl, const QString &suffix,
                             std::function<void(const QString &url, const QString &name)> onSuccess,
                             std::function<void()> onFail) {
        QNetworkRequest req{QUrl(apiUrl)};
        req.setHeader(QNetworkRequest::UserAgentHeader, "medias-downloader-qt/1.2");
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

        QNetworkReply *reply = netManager_->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, suffix, onSuccess, onFail]() {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                appendLog("[ERREUR GitHub] " + reply->errorString());
                onFail();
                return;
            }
            const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            const QJsonArray assets = doc.object().value("assets").toArray();
            for (const QJsonValue &val : assets) {
                const QJsonObject obj = val.toObject();
                const QString name = obj.value("name").toString();
                if (name.endsWith(suffix)) {
                    onSuccess(obj.value("browser_download_url").toString(), name);
                    return;
                }
            }
            appendLog("[ERREUR] Asset '" + suffix + "' introuvable.");
            onFail();
        });
    }

    void downloadFile(const QString &url, const QString &destPath, const QString &label,
                      std::function<void()> onFinished, std::function<void()> onFail) {
        auto *file = new QFile(destPath);
        if (!file->open(QIODevice::WriteOnly)) {
            appendLog("[ERREUR] Impossible d'écrire " + destPath);
            delete file;
            onFail();
            return;
        }
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader, "medias-downloader-qt/1.2");
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

        QNetworkReply *reply = netManager_->get(req);
        connect(reply, &QNetworkReply::readyRead, this, [reply, file]() { file->write(reply->readAll()); });
        connect(reply, &QNetworkReply::downloadProgress, this, [this, label](qint64 rec, qint64 tot) {
            if (tot > 0) {
                progressBar_->setRange(0, 100);
                progressBar_->setValue(static_cast<int>((rec * 100) / tot));
                progressBar_->setFormat(QString("%1 : %2 / %3 Mo")
                    .arg(label)
                    .arg(rec / (1024.0 * 1024.0), 0, 'f', 1)
                    .arg(tot / (1024.0 * 1024.0), 0, 'f', 1));
            }
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, file, destPath, onFinished, onFail]() {
            file->write(reply->readAll());
            file->close();
            delete file;
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                QFile::remove(destPath);
                appendLog("[ERREUR Téléchargement] " + reply->errorString());
                onFail();
                return;
            }
            onFinished();
        });
    }

    // Pipeline chaîné : [1/3] FFmpeg -> [2/3] Deno -> [3/3] yt-dlp
    void installAllTools() {
        if (isBusy_) return;
        setBusy(true, "[1/3] Installation FFmpeg...");
        QDir().mkpath(libDir_);
        installStepFfmpeg([this]() {
            setBusy(true, "[2/3] Installation Deno...");
            installStepDeno([this]() {
                setBusy(true, "[3/3] Installation yt-dlp...");
                installStepYtdlp([this]() {
                    appendLog("[OK] Tous les outils (ffmpeg, deno, yt-dlp) ont été traités.");
                    setBusy(false);
                    checkTools();
                });
            });
        });
    }

    void installStepFfmpeg(std::function<void()> nextStep) {
        appendLog("[1/3] Recherche de FFmpeg-Builds sur GitHub...");
        fetchGithubAssetUrl(
            "https://api.github.com/repos/BtbN/FFmpeg-Builds/releases/latest",
            "-linux64-gpl.tar.xz",
            [this, nextStep](const QString &url, const QString &name) {
                appendLog("Archive : " + name);
                auto *tmpDir = new QTemporaryDir(QDir::tempPath() + "/ffmpeg_dl_XXXXXX");
                const QString archivePath = tmpDir->filePath(name);
                downloadFile(url, archivePath, "[1/3] FFmpeg", [this, archivePath, tmpDir, nextStep]() {
                    progressBar_->setRange(0, 0);
                    progressBar_->setFormat("[1/3] Extraction FFmpeg...");
                    auto *tarProc = new QProcess(this);
                    QStringList args = {
                        "-xJf", archivePath, "--wildcards", "--strip-components=2",
                        "-C", libDir_, "*/bin/ffmpeg", "*/bin/ffprobe"
                    };
                    connect(tarProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                            this, [this, tarProc, tmpDir, nextStep](int exitCode, QProcess::ExitStatus) {
                        tarProc->deleteLater();
                        delete tmpDir;
                        const QString ff = QDir(libDir_).filePath("ffmpeg");
                        const QString fp = QDir(libDir_).filePath("ffprobe");
                        auto perms = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                     QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                                     QFileDevice::ReadOther | QFileDevice::ExeOther;
                        QFile::setPermissions(ff, perms);
                        QFile::setPermissions(fp, perms);
                        if (exitCode == 0 && QFileInfo(ff).isExecutable()) {
                            appendLog("[OK] FFmpeg installé dans " + libDir_);
                        } else {
                            appendLog("[ERREUR] Échec de l'extraction de FFmpeg.");
                        }
                        nextStep();
                    });
                    tarProc->start("tar", args);
                }, [tmpDir, nextStep]() {
                    delete tmpDir;
                    nextStep();
                });
            },
            nextStep
        );
    }

    void installStepDeno(std::function<void()> nextStep) {
        appendLog("[2/3] Recherche de Deno (runtime JS / EJS) sur GitHub...");
        fetchGithubAssetUrl(
            "https://api.github.com/repos/denoland/deno/releases/latest",
            "deno-x86_64-unknown-linux-gnu.zip",
            [this, nextStep](const QString &url, const QString &name) {
                appendLog("Archive : " + name);
                auto *tmpDir = new QTemporaryDir(QDir::tempPath() + "/deno_dl_XXXXXX");
                const QString zipPath = tmpDir->filePath(name);
                downloadFile(url, zipPath, "[2/3] Deno", [this, zipPath, tmpDir, nextStep]() {
                    progressBar_->setRange(0, 0);
                    progressBar_->setFormat("[2/3] Extraction Deno...");
                    auto *unzipProc = new QProcess(this);
                    QStringList args = {"-o", zipPath, "deno", "-d", libDir_};
                    connect(unzipProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                            this, [this, unzipProc, tmpDir, nextStep](int exitCode, QProcess::ExitStatus) {
                        unzipProc->deleteLater();
                        delete tmpDir;
                        const QString denoBin = QDir(libDir_).filePath("deno");
                        auto perms = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                     QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                                     QFileDevice::ReadOther | QFileDevice::ExeOther;
                        QFile::setPermissions(denoBin, perms);
                        if (exitCode == 0 && QFileInfo(denoBin).isExecutable()) {
                            appendLog("[OK] Deno installé dans " + denoBin);
                        } else {
                            appendLog("[ERREUR] Échec de l'extraction de Deno.");
                        }
                        nextStep();
                    });
                    unzipProc->start("unzip", args);
                }, [tmpDir, nextStep]() {
                    delete tmpDir;
                    nextStep();
                });
            },
            nextStep
        );
    }

    void installStepYtdlp(std::function<void()> nextStep) {
        appendLog("[3/3] Recherche de yt-dlp sur GitHub...");
        fetchGithubAssetUrl(
            "https://api.github.com/repos/yt-dlp/yt-dlp/releases/latest",
            "yt-dlp_linux",
            [this, nextStep](const QString &url, const QString &name) {
                appendLog("Binaire : " + name);
                const QString tmpPath = QDir(libDir_).filePath("yt-dlp.tmp");
                const QString finalPath = QDir(libDir_).filePath("yt-dlp");
                downloadFile(url, tmpPath, "[3/3] yt-dlp", [this, tmpPath, finalPath, nextStep]() {
                    QFile::remove(finalPath);
                    if (QFile::rename(tmpPath, finalPath)) {
                        QFile::setPermissions(finalPath,
                            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                            QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                            QFileDevice::ReadOther | QFileDevice::ExeOther);
                        appendLog("[OK] yt-dlp installé dans " + finalPath);
                    } else {
                        QFile::remove(tmpPath);
                        appendLog("[ERREUR] Impossible de renommer yt-dlp.");
                    }
                    nextStep();
                }, [tmpPath, nextStep]() {
                    QFile::remove(tmpPath);
                    nextStep();
                });
            },
            nextStep
        );
    }

    void checkUrlFormats() {
        if (isBusy_) return;
        const QString url = urlInput_->text().trimmed();
        if (url.isEmpty()) {
            appendLog("[ATTENTION] Veuillez saisir une URL valide.");
            return;
        }
        const QString ytdlpBin = QDir(libDir_).filePath("yt-dlp");
        if (!QFileInfo(ytdlpBin).isExecutable()) {
            appendLog("[ATTENTION] yt-dlp manquant dans ./lib. Cliquez sur Install tools.");
            return;
        }

        setBusy(true, "Analyse des formats...");
        progressBar_->setRange(0, 0);
        appendLog("Analyse des flux pour : " + url);

        QStringList args = {"--dump-single-json", "--no-playlist", "--no-warnings"};
        args << ytdlpBaseArgs() << url;

        auto *proc = new QProcess(this);
        connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, [this, proc](int exitCode, QProcess::ExitStatus) {
            const QByteArray out = proc->readAllStandardOutput();
            const QByteArray err = proc->readAllStandardError();
            proc->deleteLater();

            if (exitCode != 0) {
                appendLog("[ERREUR Check URL] " + QString::fromUtf8(err).trimmed());
                setBusy(false);
                return;
            }

            const QJsonObject root = QJsonDocument::fromJson(out).object();
            const QString title = root.value("title").toString("Média");
            const QJsonArray formats = root.value("formats").toArray();

            struct VidOpt { int h; int fps; QString label; QString val; };
            QList<VidOpt> vidOpts;
            QSet<QString> seen;
            bool hasAv1 = false;

            for (const QJsonValue &v : formats) {
                const QJsonObject f = v.toObject();
                const QString id = f.value("format_id").toString();
                const QString vc = f.value("vcodec").toString("none");
                const QString ac = f.value("acodec").toString("none");
                const QString ext = f.value("ext").toString();
                const int h = f.value("height").toInt(0);
                const int fps = static_cast<int>(f.value("fps").toDouble(0));

                if (vc != "none" && vc.startsWith("av01") && !id.contains("sr")) hasAv1 = true;

                if (vc != "none" && h > 0 && !id.contains("sr")) {
                    const QString sc = vc.section('.', 0, 0);
                    const bool muxed = (ac != "none");
                    const QString key = QString("%1_%2_%3_%4").arg(h).arg(fps).arg(sc).arg(muxed);
                    if (seen.contains(key)) continue;
                    seen.insert(key);

                    QString res = QString("%1p%2").arg(h).arg(fps > 30 ? QString::number(fps) : "");
                    if (muxed) {
                        vidOpts.append({h, fps, QString("Vidéo %1 (%2 / %3)").arg(res, sc, ext), "video:" + id});
                    } else {
                        vidOpts.append({h, fps, QString("Vidéo %1 (%2 + meilleur audio)").arg(res, sc),
                                        QString("video:%1+ba[acodec=opus]/%1+ba/%1").arg(id)});
                    }
                }
            }

            std::sort(vidOpts.begin(), vidOpts.end(), [](const VidOpt &a, const VidOpt &b) {
                return (a.h != b.h) ? (a.h > b.h) : (a.fps > b.fps);
            });

            formatCombo_->clear();
            if (hasAv1) {
                formatCombo_->addItem(
                    "Vidéo (Recommandé : Meilleur AV1 + Opus)",
                    "video:bv*[vcodec^=av01][format_id!*=sr]+ba[acodec=opus]/bv*[vcodec^=av01][format_id!*=sr]+ba/bv*+ba/b"
                );
            }
            formatCombo_->addItem("Vidéo (Meilleure qualité disponible)", "video:bv*+ba/b");
            formatCombo_->addItem("Audio seul (Opus)", "audio:ba[acodec=opus]/ba/b");
            for (const auto &o : vidOpts) {
                formatCombo_->addItem(o.label, o.val);
            }

            appendLog(QString("[OK] \"%1\" -> %2 format(s) détecté(s).").arg(title).arg(formatCombo_->count()));
            setBusy(false);
        });
        proc->start(ytdlpBin, args);
    }

    void downloadMedia() {
        if (isBusy_) return;
        const QString url = urlInput_->text().trimmed();
        if (url.isEmpty()) {
            appendLog("[ATTENTION] Veuillez saisir une URL valide.");
            return;
        }
        const QString ffmpegBin = QDir(libDir_).filePath("ffmpeg");
        const QString ytdlpBin = QDir(libDir_).filePath("yt-dlp");
        if (!QFileInfo(ffmpegBin).isExecutable() || !QFileInfo(ytdlpBin).isExecutable()) {
            appendLog("[ATTENTION] ffmpeg ou yt-dlp manquant dans ./lib. Cliquez sur Install tools.");
            return;
        }

        QDir().mkpath(mediasDir_);
        const QString outputTemplate = QDir(mediasDir_).filePath("%(title)s.%(ext)s");
        const QString formatSpec = formatCombo_->currentData().toString();
        const QString formatLabel = formatCombo_->currentText();
        const QString kind = formatSpec.section(':', 0, 0);
        const QString spec = formatSpec.section(':', 1);

        QStringList args = {"--newline", "--no-playlist", "--ffmpeg-location", libDir_};
        args << ytdlpBaseArgs();

        if (kind == "audio") {
            appendLog("Téléchargement AUDIO (Opus) vers " + mediasDir_ + "...");
            args << "-f" << (spec.isEmpty() ? "ba[acodec=opus]/ba/b" : spec)
                 << "-x" << "--audio-format" << "opus" << "--embed-metadata"
                 << "-o" << outputTemplate << url;
        } else {
            appendLog("Téléchargement VIDÉO (" + formatLabel + ") vers " + mediasDir_ + "...");
            args << "-f" << (spec.isEmpty() ? "bv*[vcodec^=av01][format_id!*=sr]+ba[acodec=opus]/bv*[vcodec^=av01][format_id!*=sr]+ba/bv*+ba/b" : spec)
                 << "--merge-output-format" << "mkv"
                 << "-o" << outputTemplate << url;
        }

        setBusy(true, "Téléchargement en cours...");
        auto *proc = new QProcess(this);
        proc->setProcessChannelMode(QProcess::MergedChannels);

        connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
            static const QRegularExpression pctRegex(R"(\[download\]\s+(\d+(?:\.\d+)?)%)");
            while (proc->canReadLine()) {
                const QString line = QString::fromUtf8(proc->readLine()).trimmed();
                if (line.isEmpty()) continue;
                appendLog(line);
                const QRegularExpressionMatch m = pctRegex.match(line);
                if (m.hasMatch()) {
                    const double pct = m.captured(1).toDouble();
                    progressBar_->setRange(0, 100);
                    progressBar_->setValue(static_cast<int>(pct));
                    progressBar_->setFormat(QString("Téléchargement : %1%").arg(pct, 0, 'f', 1));
                }
            }
        });

        connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, [this, proc](int exitCode, QProcess::ExitStatus) {
            proc->deleteLater();
            if (exitCode == 0) {
                appendLog("[OK] Média enregistré dans : " + mediasDir_);
            } else {
                appendLog(QString("[ERREUR] yt-dlp terminé avec le code %1.").arg(exitCode));
            }
            setBusy(false);
        });
        proc->start(ytdlpBin, args);
    }
};

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("medias_downloader_qt");
    app.setWindowIcon(QIcon(":/icon.png"));

    MediasDownloaderWindow window;
    window.show();
    return app.exec();
}

#include "main.moc"
