#pragma once

#include <QObject>
#include <QString>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace sony::devicecenter {

class DeviceCenterController;

class WearPlaybackController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool autoPauseEnabled READ autoPauseEnabled WRITE setAutoPauseEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool pausedByWearSensor READ pausedByWearSensor NOTIFY stateChanged)
    Q_PROPERTY(QString lastAction READ lastAction NOTIFY stateChanged)

public:
    struct MediaBackend {
        std::function<bool()> pauseIfPlaying;
        std::function<bool()> resume;
    };

    enum class MediaAction {
        None,
        Pause,
        Resume
    };

    struct TransitionDecision {
        MediaAction action{MediaAction::None};
        bool nextPausedByUs{false};
    };

    explicit WearPlaybackController(
        DeviceCenterController* controller,
        QObject* parent = nullptr,
        const QString& settingsFile = {},
        MediaBackend backend = {});
    ~WearPlaybackController() override;

    [[nodiscard]] bool supported() const;
    [[nodiscard]] bool autoPauseEnabled() const;
    [[nodiscard]] bool pausedByWearSensor() const;
    [[nodiscard]] QString lastAction() const;

    Q_INVOKABLE void setAutoPauseEnabled(bool enabled);

    // Pure helper for deterministic unit testing.
    [[nodiscard]] static TransitionDecision decideTransition(
        const QString& prevState,
        const QString& newState,
        bool enabled,
        bool pausedByUs);
    [[nodiscard]] static bool isRemovedState(const QString& state);

signals:
    void settingsChanged();
    void stateChanged();

private slots:
    void _onControllerStateChanged();

private:
    struct WorkerTask {
        MediaAction action{MediaAction::None};
        uint64_t generation{0};
    };

    void _loadSettings();
    void _saveSettings() const;
    void _startWorker();
    void _stopWorker();
    void _enqueueTask(MediaAction action, uint64_t generation);
    void _workerLoop();

    DeviceCenterController* _controller{nullptr};
    QString _settingsFile;
    MediaBackend _backend;
    bool _hasCustomBackend{false};

    bool _autoPauseEnabled{true};
    bool _pausedByWearSensor{false};
    QString _lastWearingState{QStringLiteral("unknown")};
    QString _lastAction;
    uint64_t _generation{0};

    std::mutex _workerMutex;
    std::condition_variable _workerCv;
    std::deque<WorkerTask> _tasks;
    bool _stopping{false};
    std::thread _workerThread;
};

} // namespace sony::devicecenter
