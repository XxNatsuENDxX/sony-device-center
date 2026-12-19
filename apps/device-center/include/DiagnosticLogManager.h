#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

#include <deque>
#include <mutex>

namespace sony::devicecenter {

class DeviceCenterController;
class NativeLdacController;

class DiagnosticLogManager final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString lastExportPath READ lastExportPath NOTIFY exportStateChanged)
    Q_PROPERTY(QString lastExportStatus READ lastExportStatus NOTIFY exportStateChanged)
    Q_PROPERTY(bool lastExportError READ lastExportError NOTIFY exportStateChanged)

public:
    static constexpr std::size_t kMaxLines = 4000u;

    explicit DiagnosticLogManager(DeviceCenterController* controller = nullptr,
                                  NativeLdacController* nativeLdac = nullptr,
                                  QObject* parent = nullptr);
    ~DiagnosticLogManager() override;

    void attachControllers(DeviceCenterController* controller, NativeLdacController* nativeLdac);
    void setBtstackLogPath(const QString& path);
    void install();
    void uninstall();

    [[nodiscard]] QString lastExportPath() const;
    [[nodiscard]] QString lastExportStatus() const;
    [[nodiscard]] bool lastExportError() const;

    [[nodiscard]] QString buildReportText() const;

    Q_INVOKABLE bool exportLogs();
    Q_INVOKABLE bool exportLogsToFile(const QString& filePath);

signals:
    void exportStateChanged();

private:
    void _appendLine(const QString& formattedLine);
    static void _qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message);
    [[nodiscard]] QString _readBtstackLogTail(qint64 maxBytes = 65536) const;

    mutable std::mutex _mutex;
    std::deque<QString> _lines;

    QPointer<DeviceCenterController> _controller;
    QPointer<NativeLdacController> _nativeLdac;
    QString _btstackLogPath;

    QString _lastExportPath;
    QString _lastExportStatus;
    bool _lastExportError{false};
    bool _installed{false};
};

} // namespace sony::devicecenter
