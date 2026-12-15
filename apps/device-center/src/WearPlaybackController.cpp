#include "WearPlaybackController.h"
#include "DeviceCenterController.h"

#include <QMetaObject>
#include <QSettings>

#if defined(Q_OS_WIN)
// Undefine Qt keyword macros before including C++/WinRT headers.
#ifdef emit
#undef emit
#endif
#ifdef signals
#undef signals
#endif
#ifdef slots
#undef slots
#endif

#ifndef WINRT_LEAN_AND_MEAN
#define WINRT_LEAN_AND_MEAN
#endif
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#endif

namespace sony::devicecenter {

namespace {

#if defined(Q_OS_WIN)
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;

struct WinGsmtcBackend {
    std::string lastPausedAppId;

    bool pauseIfPlaying() {
        try {
            auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            if (!mgr) {
                return false;
            }
            GlobalSystemMediaTransportControlsSession target{nullptr};
            if (auto cur = mgr.GetCurrentSession()) {
                if (auto pb = cur.GetPlaybackInfo();
                    pb && pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                    target = cur;
                }
            }
            if (!target) {
                for (const auto& session : mgr.GetSessions()) {
                    if (auto pb = session.GetPlaybackInfo();
                        pb && pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                        target = session;
                        break;
                    }
                }
            }
            if (!target) {
                return false;
            }
            lastPausedAppId = winrt::to_string(target.SourceAppUserModelId());
            return target.TryPauseAsync().get();
        } catch (...) {
            return false;
        }
    }

    bool resume() {
        try {
            auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            if (!mgr) {
                return false;
            }
            GlobalSystemMediaTransportControlsSession target{nullptr};
            if (!lastPausedAppId.empty()) {
                const auto wideId = winrt::to_hstring(lastPausedAppId);
                for (const auto& session : mgr.GetSessions()) {
                    if (session.SourceAppUserModelId() == wideId) {
                        target = session;
                        break;
                    }
                }
            }
            if (!target) {
                target = mgr.GetCurrentSession();
            }
            if (!target) {
                return false;
            }
            if (auto pb = target.GetPlaybackInfo();
                pb && pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                lastPausedAppId.clear();
                return false;
            }
            const bool ok = target.TryPlayAsync().get();
            if (ok) {
                lastPausedAppId.clear();
            }
            return ok;
        } catch (...) {
            return false;
        }
    }
};
#endif

} // namespace

WearPlaybackController::WearPlaybackController(
    DeviceCenterController* controller,
    QObject* parent,
    const QString& settingsFile,
    MediaBackend backend)
    : QObject(parent),
      _controller(controller),
      _settingsFile(settingsFile),
      _backend(std::move(backend)),
      _hasCustomBackend(static_cast<bool>(_backend.pauseIfPlaying) || static_cast<bool>(_backend.resume)) {
    _loadSettings();
    if (_controller) {
        _lastWearingState = _controller->wearingState();
        connect(_controller, &DeviceCenterController::stateChanged,
                this, &WearPlaybackController::_onControllerStateChanged);
    }
    if (!_hasCustomBackend && supported()) {
        _startWorker();
    }
}

WearPlaybackController::~WearPlaybackController() {
    _stopWorker();
}

bool WearPlaybackController::supported() const {
#if defined(Q_OS_WIN)
    return true;
#else
    return false;
#endif
}

bool WearPlaybackController::autoPauseEnabled() const { return _autoPauseEnabled; }
bool WearPlaybackController::pausedByWearSensor() const { return _pausedByWearSensor; }
QString WearPlaybackController::lastAction() const { return _lastAction; }

void WearPlaybackController::setAutoPauseEnabled(bool enabled) {
    if (_autoPauseEnabled == enabled) {
        return;
    }
    _autoPauseEnabled = enabled;
    ++_generation;
    if (!_autoPauseEnabled) {
        _pausedByWearSensor = false;
        _lastAction.clear();
        Q_EMIT stateChanged();
    }
    _saveSettings();
    Q_EMIT settingsChanged();
}

bool WearPlaybackController::isRemovedState(const QString& state) {
    return state == QLatin1String("off_head") ||
           state == QLatin1String("left_off") ||
           state == QLatin1String("right_off");
}

WearPlaybackController::TransitionDecision WearPlaybackController::decideTransition(
    const QString& prevState,
    const QString& newState,
    bool enabled,
    bool pausedByUs) {
    if (newState.isEmpty() || newState == QLatin1String("unknown")) {
        return {MediaAction::None, false};
    }
    if (!enabled) {
        return {MediaAction::None, false};
    }
    if (prevState == QLatin1String("worn") && isRemovedState(newState)) {
        return {MediaAction::Pause, pausedByUs};
    }
    if (isRemovedState(prevState) && newState == QLatin1String("worn") && pausedByUs) {
        return {MediaAction::Resume, false};
    }
    return {MediaAction::None, pausedByUs};
}

void WearPlaybackController::_onControllerStateChanged() {
    if (!_controller) {
        return;
    }
    const QString nextState = _controller->isConnected() ? _controller->wearingState() : QStringLiteral("unknown");
    if (nextState == _lastWearingState) {
        return;
    }
    const QString prevState = _lastWearingState;
    _lastWearingState = nextState;

    const TransitionDecision decision = decideTransition(
        prevState, nextState, _autoPauseEnabled, _pausedByWearSensor);

    if (decision.action == MediaAction::None) {
        if (_pausedByWearSensor != decision.nextPausedByUs) {
            _pausedByWearSensor = decision.nextPausedByUs;
            Q_EMIT stateChanged();
        }
        return;
    }

    const uint64_t gen = ++_generation;
    if (_hasCustomBackend) {
        bool ok = false;
        if (decision.action == MediaAction::Pause && _backend.pauseIfPlaying) {
            ok = _backend.pauseIfPlaying();
            _pausedByWearSensor = ok;
            if (ok) {
                _lastAction = QStringLiteral("paused");
            }
        } else if (decision.action == MediaAction::Resume && _backend.resume) {
            ok = _backend.resume();
            _pausedByWearSensor = false;
            if (ok) {
                _lastAction = QStringLiteral("resumed");
            }
        }
        Q_EMIT stateChanged();
        return;
    }

    if (supported()) {
        _enqueueTask(decision.action, gen);
    }
}

void WearPlaybackController::_loadSettings() {
    QSettings s = _settingsFile.isEmpty()
        ? QSettings(QStringLiteral("SonyBridge"), QStringLiteral("SonyDeviceCenter"))
        : QSettings(_settingsFile, QSettings::IniFormat);
    _autoPauseEnabled = s.value(QStringLiteral("wear/autoPauseEnabled"), true).toBool();
}

void WearPlaybackController::_saveSettings() const {
    QSettings s = _settingsFile.isEmpty()
        ? QSettings(QStringLiteral("SonyBridge"), QStringLiteral("SonyDeviceCenter"))
        : QSettings(_settingsFile, QSettings::IniFormat);
    s.setValue(QStringLiteral("wear/autoPauseEnabled"), _autoPauseEnabled);
    s.sync();
}

void WearPlaybackController::_startWorker() {
    if (_workerThread.joinable()) {
        return;
    }
    _stopping = false;
    _workerThread = std::thread(&WearPlaybackController::_workerLoop, this);
}

void WearPlaybackController::_stopWorker() {
    {
        std::lock_guard lock(_workerMutex);
        _stopping = true;
        _tasks.clear();
    }
    _workerCv.notify_all();
    if (_workerThread.joinable()) {
        _workerThread.join();
    }
}

void WearPlaybackController::_enqueueTask(MediaAction action, uint64_t generation) {
    {
        std::lock_guard lock(_workerMutex);
        _tasks.push_back({action, generation});
    }
    _workerCv.notify_one();
}

void WearPlaybackController::_workerLoop() {
#if defined(Q_OS_WIN)
    // Run GSMTC WinRT async operations in a dedicated MTA thread rather than Qt's STA GUI thread.
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    WinGsmtcBackend gsmtc;

    while (true) {
        WorkerTask task;
        {
            std::unique_lock lock(_workerMutex);
            _workerCv.wait(lock, [this]() { return _stopping || !_tasks.empty(); });
            if (_stopping) {
                break;
            }
            task = _tasks.front();
            _tasks.pop_front();
        }

        bool ok = false;
        bool nextPausedByUs = false;
        QString nextActionStr;
        if (task.action == MediaAction::Pause) {
            ok = gsmtc.pauseIfPlaying();
            nextPausedByUs = ok;
            if (ok) {
                nextActionStr = QStringLiteral("paused");
            }
        } else if (task.action == MediaAction::Resume) {
            ok = gsmtc.resume();
            nextPausedByUs = false;
            if (ok) {
                nextActionStr = QStringLiteral("resumed");
            }
        }

        const uint64_t gen = task.generation;
        QMetaObject::invokeMethod(this, [this, gen, nextPausedByUs, nextActionStr, ok]() {
            if (gen != _generation) {
                return;
            }
            _pausedByWearSensor = nextPausedByUs;
            if (ok && !nextActionStr.isEmpty()) {
                _lastAction = nextActionStr;
            }
            Q_EMIT stateChanged();
        }, Qt::QueuedConnection);
    }

    winrt::uninit_apartment();
#endif
}

} // namespace sony::devicecenter
