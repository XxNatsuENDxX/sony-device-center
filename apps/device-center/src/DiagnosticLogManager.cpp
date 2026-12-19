#include "DiagnosticLogManager.h"

#include "DeviceCenterController.h"
#include "NativeLdacController.h"
#include "sony/transport/Logger.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTextStream>

#include <algorithm>

namespace sony::devicecenter {

namespace {

std::mutex gActiveLogMutex;
DiagnosticLogManager* gActiveLogManager = nullptr;
QtMessageHandler gPrevQtHandler = nullptr;

QString defaultBtstackLogPath() {
#if defined(Q_OS_WIN)
    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    if (!localAppData.isEmpty()) {
        return QDir(localAppData).filePath(QStringLiteral("SonyBridge/Sony Device Center/native-btstack.log"));
    }
#endif
    return QDir(QDir::tempPath()).filePath(QStringLiteral("sony-device-center/native-btstack.log"));
}

QString flattenLine(QString s) {
    s.replace(QStringLiteral("\r\n"), QStringLiteral(" | "));
    s.replace(QLatin1Char('\n'), QStringLiteral(" | "));
    s.replace(QLatin1Char('\r'), QStringLiteral(" | "));
    return s;
}

QString qtMsgTypeToString(QtMsgType type) {
    switch (type) {
        case QtDebugMsg: return QStringLiteral("DEBUG");
        case QtInfoMsg: return QStringLiteral("INFO");
        case QtWarningMsg: return QStringLiteral("WARN");
        case QtCriticalMsg: return QStringLiteral("ERROR");
        case QtFatalMsg: return QStringLiteral("FATAL");
    }
    return QStringLiteral("INFO");
}

QString timestampNow() {
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

} // namespace

DiagnosticLogManager::DiagnosticLogManager(DeviceCenterController* controller,
                                           NativeLdacController* nativeLdac,
                                           QObject* parent)
    : QObject(parent)
    , _controller(controller)
    , _nativeLdac(nativeLdac)
    , _btstackLogPath(defaultBtstackLogPath()) {}

DiagnosticLogManager::~DiagnosticLogManager() {
    uninstall();
}

void DiagnosticLogManager::attachControllers(DeviceCenterController* controller,
                                             NativeLdacController* nativeLdac) {
    _controller = controller;
    _nativeLdac = nativeLdac;
}

void DiagnosticLogManager::setBtstackLogPath(const QString& path) {
    std::lock_guard<std::mutex> lock(_mutex);
    _btstackLogPath = path;
}

void DiagnosticLogManager::install() {
    if (_installed) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(gActiveLogMutex);
        gActiveLogManager = this;
        gPrevQtHandler = qInstallMessageHandler(&DiagnosticLogManager::_qtMessageHandler);
    }

    sony::Logger::setLogLevel(sony::LogLevel::Debug);
    sony::Logger::setLogSink([this](sony::LogLevel level, std::string_view category, std::string_view message) {
        const QString lvl = QString::fromUtf8(sony::to_string(level).data(), static_cast<qsizetype>(sony::to_string(level).size()));
        const QString cat = QString::fromUtf8(category.data(), static_cast<qsizetype>(category.size()));
        const QString msg = flattenLine(QString::fromUtf8(message.data(), static_cast<qsizetype>(message.size())));
        _appendLine(QStringLiteral("[%1] [%2] [%3] %4").arg(timestampNow(), lvl, cat, msg));
    });

    _installed = true;
    _appendLine(QStringLiteral("[%1] [INFO] [app.logs] Diagnostic log capture started").arg(timestampNow()));
}

void DiagnosticLogManager::uninstall() {
    if (!_installed) {
        return;
    }
    _installed = false;

    sony::Logger::resetLogSink();
    {
        std::lock_guard<std::mutex> lock(gActiveLogMutex);
        if (gActiveLogManager == this) {
            qInstallMessageHandler(gPrevQtHandler);
            gPrevQtHandler = nullptr;
            gActiveLogManager = nullptr;
        }
    }
}

void DiagnosticLogManager::_appendLine(const QString& formattedLine) {
    std::lock_guard<std::mutex> lock(_mutex);
    if (_lines.size() >= kMaxLines) {
        _lines.pop_front();
    }
    _lines.push_back(formattedLine);
}

void DiagnosticLogManager::_qtMessageHandler(QtMsgType type,
                                             const QMessageLogContext& context,
                                             const QString& message) {
    DiagnosticLogManager* target = nullptr;
    QtMessageHandler prev = nullptr;
    {
        std::lock_guard<std::mutex> lock(gActiveLogMutex);
        target = gActiveLogManager;
        prev = gPrevQtHandler;
    }

    if (target && type != QtDebugMsg) {
        const QString cat = context.category ? QString::fromUtf8(context.category) : QStringLiteral("qt");
        target->_appendLine(QStringLiteral("[%1] [%2] [qt.%3] %4")
                                .arg(timestampNow(), qtMsgTypeToString(type), cat, flattenLine(message)));
    }
    if (prev) {
        prev(type, context, message);
    }
}

QString DiagnosticLogManager::lastExportPath() const {
    return _lastExportPath;
}

QString DiagnosticLogManager::lastExportStatus() const {
    return _lastExportStatus;
}

bool DiagnosticLogManager::lastExportError() const {
    return _lastExportError;
}

QString DiagnosticLogManager::_readBtstackLogTail(qint64 maxBytes) const {
    QString path;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        path = _btstackLogPath;
    }
    if (path.isEmpty()) {
        return {};
    }
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const qint64 sz = file.size();
    if (sz > maxBytes) {
        file.seek(sz - maxBytes);
    }
    const QByteArray bytes = file.readAll();
    QString text = QString::fromUtf8(bytes);
    if (sz > maxBytes) {
        const int nl = text.indexOf(QLatin1Char('\n'));
        if (nl >= 0 && nl + 1 < text.size()) {
            text = QStringLiteral("... (truncated to last %1 bytes)\n").arg(maxBytes) + text.mid(nl + 1);
        }
    }
    return text;
}

QString DiagnosticLogManager::buildReportText() const {
    QString out;
    QTextStream ts(&out);

    ts << "========================================\n";
    ts << "Sony Device Center - Diagnostic Report\n";
    ts << "========================================\n";
    ts << "Exported At : " << QDateTime::currentDateTime().toString(Qt::ISODateWithMs) << "\n";
#ifdef SONY_DEVICE_CENTER_VERSION
    ts << "App Version : " << QStringLiteral(SONY_DEVICE_CENTER_VERSION) << "\n";
#endif
    ts << "OS          : " << QSysInfo::prettyProductName() << " (" << QSysInfo::currentCpuArchitecture() << ")\n";
    ts << "Qt Version  : " << QString::fromLatin1(qVersion()) << "\n\n";

    ts << "--- Device Snapshot ---\n";
    if (_controller) {
        ts << "Connected         : " << (_controller->isConnected() ? "true" : "false") << "\n";
        ts << "Connection State  : " << _controller->connectionState() << "\n";
        ts << "Device Name       : " << _controller->deviceName() << "\n";
        ts << "Hardware Model    : " << _controller->hardwareModelName() << "\n";
        ts << "Device Color      : " << _controller->deviceColor() << "\n";
        ts << "Address           : " << _controller->deviceAddress() << "\n";
        ts << "Codec             : " << _controller->codec() << "\n";
        ts << "Battery Main      : " << _controller->batteryLevel() << "\n";
        ts << "Battery L / R / C : " << _controller->batteryLeft() << " / "
           << _controller->batteryRight() << " / " << _controller->batteryCase()
           << " (effectiveCase=" << _controller->effectiveBatteryCase() << ")\n";
        ts << "Charging          : " << (_controller->isCharging() ? "true" : "false") << "\n";
        ts << "Noise Control     : " << _controller->noiseControlMode()
           << " (ambient=" << _controller->ambientLevel() << ")\n";
        ts << "EQ Preset         : " << _controller->equalizerPresetName() << "\n";
        ts << "ULT / Extra Bass  : " << _controller->ultMode()
           << " / " << (_controller->extraBass() ? "on" : "off")
           << " (" << _controller->extraBassLevel() << ")\n";
        ts << "DSEE              : " << (_controller->dsee() ? "on" : "off")
           << " (active=" << (_controller->dseeActive() ? "true" : "false")
           << ", type=" << _controller->dseeType() << ")\n";
        ts << "Multipoint        : " << (_controller->multipoint() ? "on" : "off") << "\n";
        ts << "Conn Priority     : " << _controller->connectionPriority() << "\n";
        if (!_controller->lastError().isEmpty()) {
            ts << "Last Error        : " << _controller->lastError() << "\n";
        }
        const QVariantMap features = _controller->featureStatus();
        if (!features.isEmpty()) {
            ts << "Features:\n";
            for (auto it = features.cbegin(); it != features.cend(); ++it) {
                const QVariantMap entry = it.value().toMap();
                const QString avail = entry.value(QStringLiteral("availability")).toString();
                const QString err = entry.value(QStringLiteral("error")).toString();
                ts << "  - " << it.key() << ": " << avail;
                if (!err.isEmpty()) {
                    ts << " (error: " << err << ")";
                }
                ts << "\n";
            }
        }
    } else {
        ts << "(no DeviceCenterController attached)\n";
    }
    ts << "\n";

    ts << "--- Native LDAC Engine Snapshot ---\n";
    if (_nativeLdac) {
        ts << "Available         : " << (_nativeLdac->available() ? "true" : "false") << "\n";
        ts << "Integrated Engine : " << (_nativeLdac->useIntegratedEngine() ? "true" : "false") << "\n";
        ts << "WinUSB Installed  : " << (_nativeLdac->winUsbInstalled() ? "true" : "false") << "\n";
        ts << "Primary Adapter   : " << _nativeLdac->primaryUsbAdapterName() << "\n";
        ts << "Engine Running    : " << (_nativeLdac->engineRunning() ? "true" : "false") << "\n";
        ts << "HCI Ready         : " << (_nativeLdac->hciReady() ? "true" : "false") << "\n";
        ts << "Connecting        : " << (_nativeLdac->connecting() ? "true" : "false") << "\n";
        ts << "Streaming         : " << (_nativeLdac->streaming() ? "true" : "false") << "\n";
        ts << "State Text        : " << _nativeLdac->stateText() << "\n";
        ts << "Target Address    : " << _nativeLdac->targetDeviceAddress() << "\n";
        ts << "Preferred Codec   : " << _nativeLdac->preferredCodec() << "\n";
        ts << "Quality Mode      : " << _nativeLdac->qualityMode() << "\n";
        ts << "Preferred SR (Hz) : " << _nativeLdac->preferredSampleRate() << "\n";
        ts << "Audio Device ID   : " << (_nativeLdac->selectedAudioDeviceId().isEmpty()
                                            ? QStringLiteral("<Windows Default (Auto)>")
                                            : _nativeLdac->selectedAudioDeviceId()) << "\n";
        ts << "Active Codec      : " << _nativeLdac->activeCodecSummary()
           << " (" << _nativeLdac->activeBitrateKbps() << " kbps, "
           << _nativeLdac->activeSampleRate() << " Hz)\n";
        ts << "Packets Sent      : " << _nativeLdac->packetsSent() << "\n";
        if (!_nativeLdac->lastError().isEmpty()) {
            ts << "Last Error        : " << _nativeLdac->lastError() << "\n";
        }
    } else {
        ts << "(no NativeLdacController attached)\n";
    }
    ts << "\n";

    ts << "--- Session Logs (Protocol / App / Qt) ---\n";
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_lines.empty()) {
            ts << "(no session logs recorded)\n";
        } else {
            for (const QString& line : _lines) {
                ts << line << "\n";
            }
        }
    }
    ts << "\n";

    ts << "--- Native BTstack Log Tail ---\n";
    const QString btTail = _readBtstackLogTail();
    if (btTail.isEmpty()) {
        ts << "(no native-btstack.log found)\n";
    } else {
        ts << btTail;
        if (!btTail.endsWith(QLatin1Char('\n'))) {
            ts << "\n";
        }
    }

    return out;
}

bool DiagnosticLogManager::exportLogs() {
    if (!qobject_cast<QApplication*>(QCoreApplication::instance())) {
        _lastExportError = true;
        _lastExportStatus = QStringLiteral("File dialog unavailable in headless mode");
        emit exportStateChanged();
        return false;
    }

    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString defaultFile = QDir(docsDir.isEmpty() ? QDir::homePath() : docsDir)
                                    .filePath(QStringLiteral("sony-device-center-logs-%1.txt").arg(stamp));

    const QString title = _controller
        ? _controller->t(QStringLiteral("logs_export_btn"))
        : QStringLiteral("Export Logs (.txt)");

    QString chosen = QFileDialog::getSaveFileName(
        nullptr,
        title,
        defaultFile,
        QStringLiteral("Text Files (*.txt);;All Files (*.*)"));
    if (chosen.isEmpty()) {
        return false;
    }
    if (QFileInfo(chosen).suffix().isEmpty()) {
        chosen += QStringLiteral(".txt");
    }
    return exportLogsToFile(chosen);
}

bool DiagnosticLogManager::exportLogsToFile(const QString& filePath) {
    if (filePath.trimmed().isEmpty()) {
        _lastExportError = true;
        _lastExportStatus = QStringLiteral("Invalid export file path");
        emit exportStateChanged();
        return false;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        _lastExportError = true;
        _lastExportStatus = file.errorString();
        emit exportStateChanged();
        return false;
    }

    const QByteArray payload = buildReportText().toUtf8();
    const qint64 written = file.write(payload);
    file.close();
    if (written != payload.size()) {
        _lastExportError = true;
        _lastExportStatus = file.errorString();
        emit exportStateChanged();
        return false;
    }

    _lastExportError = false;
    _lastExportPath = filePath;
    _lastExportStatus = QFileInfo(filePath).fileName();
    emit exportStateChanged();
    return true;
}

} // namespace sony::devicecenter
