#include "AppController.h"

#include "CropArea.h"
#include "FragmentNaming.h"
#include "FramePreview.h"
#include "KeyMapping.h"
#include "KeyframeScanner.h"
#include "TimeFormat.h"

#include <QFileInfo>
#include <QMetaObject>

namespace {

// Longer than the time by which decoding of a keyframe precedes its display, shorter than a usual group of pictures.
constexpr double seekMarginWithoutIndex = 0.5;

} // namespace

AppController::AppController(QObject *parent) : QObject(parent) {
    // A keyframe search, the scan of the file and a cut or an audio export run at the same time.
    m_pool.setMaxThreadCount(3);
}

AppController::~AppController() {
    // Closing the window during a cut or an audio export cancels it (F-18, F-38).
    m_cancelSaving = true;
    stopKeyframeScan();
    m_pool.waitForDone();
}

MpvObject *AppController::player() const {
    return m_player;
}

void AppController::setPlayer(MpvObject *player) {
    if (player == m_player) {
        return;
    }

    m_player = player;
    connect(player, &MpvObject::fileLoaded, this, &AppController::handleFileLoaded);
    connect(player, &MpvObject::loadFailed, this, &AppController::failOpening);
    connect(player, &MpvObject::seekCompleted, this, &AppController::handleSeekCompleted);
    connect(player, &MpvObject::positionChanged, this, &AppController::handlePositionChanged);
    connect(player, &MpvObject::pausedChanged, this, &AppController::handlePausedChanged);
    emit playerChanged();
}

bool AppController::ready() const {
    return m_ready;
}

QString AppController::videoName() const {
    return QFileInfo(m_videoPath).fileName();
}

QString AppController::videoPath() const {
    return m_videoPath;
}

double AppController::startMarker() const {
    return m_markers.start;
}

double AppController::endMarker() const {
    return m_markers.end;
}

QList<double> AppController::keyframes() const {
    return m_keyframes;
}

bool AppController::selectingArea() const {
    return m_selectingArea;
}

void AppController::setSelectingArea(bool selecting) {
    if (selecting == m_selectingArea || m_saving || (selecting && !m_ready)) {
        return;
    }

    m_selectingArea = selecting;
    m_area = {};
    emit areaChanged();
    emit canSaveChanged();
}

QRectF AppController::area() const {
    return m_area;
}

void AppController::selectArea(const QRectF &area) {
    const QSize size = m_player->videoSize();

    if (!m_selectingArea || m_saving ||
        !svc::isUsableArea({area.x(), area.y(), area.width(), area.height()}, size.width(), size.height())) {
        return;
    }

    m_area = area;
    emit areaChanged();
    emit canSaveChanged();
}

// The markers have settled and nothing is being saved.
bool AppController::canSave() const {
    return m_ready && !m_saving && !m_lookupRunning && m_lookups.empty() && m_markers.start < m_markers.end;
}

bool AppController::canCut() const {
    return canSave() && (!m_area.isEmpty() || !svc::isWholeVideo(m_markers, m_video));
}

bool AppController::canExportAudio() const {
    return canSave() && m_audioTrackCount > 0;
}

bool AppController::saving() const {
    return m_saving;
}

int AppController::saveProgress() const {
    return m_saveProgress;
}

QString AppController::message() const {
    return m_message;
}

bool AppController::messageIsError() const {
    return m_messageIsError;
}

void AppController::start(const QString &path) {
    if (path.isEmpty()) {
        emit fileRequested();
    } else {
        // mpv and FFmpeg would take the start of a relative path such as "a:b.mkv" for a protocol.
        openFile(QFileInfo(path).absoluteFilePath());
    }
}

void AppController::openUrl(const QUrl &url) {
    openFile(url.toLocalFile());
}

void AppController::openFile(const QString &path) {
    const int generation = ++m_generation;
    m_lookups.clear();
    m_stepPending = false;
    m_steppedTo.reset();
    m_fragmentPlayback = FragmentPlayback::Off;
    m_ready = false;
    m_selectingArea = false;
    m_area = {};
    m_videoPath.clear();
    stopKeyframeScan();
    m_keyframes.clear();
    emit keyframesChanged();
    emit areaChanged();
    emit readyChanged();
    emit canSaveChanged();

    m_pool.start([this, generation, path] {
        QString error;
        const std::shared_ptr<svc::KeyframeFinder> finder = svc::KeyframeFinder::open(path, &error);
        double firstKeyframe = 0;

        if (finder) {
            const svc::KeyframeNeighbours around = finder->neighbours(0);

            if (around.before) {
                firstKeyframe = *around.before;
            } else if (around.after) {
                firstKeyframe = *around.after;
            } else {
                error = tr("The video has no keyframes.");
            }
        }

        QMetaObject::invokeMethod(
            this, [=, this] { finishOpening(generation, path, finder, firstKeyframe, error); }, Qt::QueuedConnection);
    });
}

void AppController::finishOpening(int generation, const QString &path,
                                  const std::shared_ptr<svc::KeyframeFinder> &finder, double firstKeyframe,
                                  const QString &error) {
    if (generation != m_generation) {
        return;
    }

    if (!error.isEmpty()) {
        failOpening(error);

        return;
    }

    m_videoPath = path;
    m_finder = finder;
    m_firstKeyframe = firstKeyframe;
    // No task uses the finder before the file is ready.
    m_audioTrackCount = finder->audioTrackCount();
    m_player->loadFile(path, finder->hasSeekIndex() ? 0 : seekMarginWithoutIndex);
}

void AppController::handleFileLoaded() {
    if (m_videoPath.isEmpty()) {
        return;
    }

    if (m_player->duration() <= 0) {
        failOpening(tr("The length of the video is unknown."));

        return;
    }

    m_video = {m_firstKeyframe, m_player->duration()};
    m_markers = svc::initialMarkers(m_video);
    m_ready = true;
    emit readyChanged();
    emit markersChanged();
    emit canSaveChanged();
    startKeyframeScan();
}

void AppController::startKeyframeScan() {
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancelScan = cancel;

    m_pool.start([this, cancel, path = m_videoPath, generation = m_generation] {
        svc::scanKeyframes(path, *cancel, [this, generation](const std::vector<double> &keyframes) {
            QMetaObject::invokeMethod(
                this, [=, this] { addKeyframes(generation, keyframes); }, Qt::QueuedConnection);
        });
    });
}

void AppController::stopKeyframeScan() {
    if (m_cancelScan) {
        *m_cancelScan = true;
    }
}

void AppController::addKeyframes(int generation, const std::vector<double> &keyframes) {
    if (generation == m_generation) {
        m_keyframes.append(QList<double>(keyframes.begin(), keyframes.end()));
        emit keyframesChanged();
    }
}

void AppController::failOpening(const QString &error) {
    m_ready = false;
    m_videoPath.clear();
    emit readyChanged();
    emit canSaveChanged();
    emit openFailed(error);
}

void AppController::seekTo(double seconds) {
    m_steppedTo.reset();
    m_fragmentPlayback = FragmentPlayback::Off;
    m_player->seek(seconds);
}

void AppController::scrubTo(double seconds) {
    m_steppedTo.reset();
    m_fragmentPlayback = FragmentPlayback::Off;
    m_player->seekFast(seconds);
}

void AppController::stepKeyframe(int direction) {
    if (!m_ready || m_stepPending) {
        return;
    }

    m_stepPending = true;
    m_fragmentPlayback = FragmentPlayback::Off;
    enqueueLookup(direction < 0 ? LookupKind::PreviousKeyframe : LookupKind::NextKeyframe);
}

void AppController::setStart() {
    if (m_ready && !m_saving) {
        enqueueLookup(LookupKind::SetStart);
    }
}

void AppController::setEnd() {
    if (m_ready && !m_saving) {
        enqueueLookup(LookupKind::SetEnd);
    }
}

void AppController::enqueueLookup(LookupKind kind) {
    m_lookups.push_back({kind, m_steppedTo.value_or(m_player->position())});
    emit canSaveChanged();
    runNextLookup();
}

void AppController::runNextLookup() {
    if (m_lookupRunning || m_lookups.empty()) {
        return;
    }

    const Lookup lookup = m_lookups.front();
    m_lookups.pop_front();
    m_lookupRunning = true;

    m_pool.start([this, lookup, finder = m_finder, markers = m_markers, video = m_video, generation = m_generation] {
        const svc::KeyframeLookup neighbours = [&finder](double seconds) { return finder->neighbours(seconds); };
        LookupResult result{markers, false, std::nullopt};

        switch (lookup.kind) {
        case LookupKind::SetStart:
            result.markers = svc::placeStart(markers, video, lookup.position, neighbours);

            break;
        case LookupKind::SetEnd:
            result.markers = svc::placeEnd(markers, video, lookup.position, neighbours);

            break;
        case LookupKind::PreviousKeyframe:
            result.isStep = true;
            result.seekTarget = neighbours(lookup.position - 2 * svc::timeTolerance).before;

            break;
        case LookupKind::NextKeyframe:
            result.isStep = true;
            result.seekTarget = neighbours(lookup.position).after;

            break;
        }

        QMetaObject::invokeMethod(
            this, [=, this] { finishLookup(generation, result); }, Qt::QueuedConnection);
    });
}

void AppController::finishLookup(int generation, const LookupResult &result) {
    m_lookupRunning = false;

    if (generation == m_generation) {
        m_markers = result.markers;
        emit markersChanged();

        if (result.isStep && m_stepPending) {
            if (result.seekTarget && m_player->seek(*result.seekTarget)) {
                m_steppedTo = m_player->paused() ? result.seekTarget : std::nullopt;
            } else {
                // Without a seek no seekCompleted comes to end the step.
                m_stepPending = false;
            }
        }
    }

    emit canSaveChanged();
    runNextLookup();
}

void AppController::playFragment() {
    if (!m_ready) {
        return;
    }

    m_steppedTo.reset();
    m_fragmentPlayback = FragmentPlayback::Seeking;
    m_player->seek(m_markers.start);
    m_player->setPaused(false);
}

void AppController::handleSeekCompleted() {
    m_stepPending = false;

    if (m_fragmentPlayback == FragmentPlayback::Seeking) {
        m_fragmentPlayback = FragmentPlayback::Playing;
    }
}

void AppController::handlePositionChanged() {
    if (m_fragmentPlayback == FragmentPlayback::Playing && m_player->position() >= m_markers.end - svc::timeTolerance) {
        m_fragmentPlayback = FragmentPlayback::Off;
        m_player->setPaused(true);
    }
}

void AppController::handlePausedChanged() {
    m_steppedTo.reset();

    if (m_player->paused()) {
        m_fragmentPlayback = FragmentPlayback::Off;
    }
}

void AppController::cut() {
    if (!canCut()) {
        return;
    }

    const QString targetPath = svc::fragmentPath(m_videoPath);
    const bool toVideoEnd = svc::sameTime(m_markers.end, m_video.end);
    svc::CutRequest request{m_videoPath, targetPath, m_markers.start,
                            toVideoEnd ? std::nullopt : std::optional<double>(m_markers.end), std::nullopt};

    if (!m_area.isEmpty()) {
        request.area = svc::CropArea{m_area.x(), m_area.y(), m_area.width(), m_area.height()};
    }

    startSaving();

    m_pool.start([this, request, targetPath, progress = progressReporter()] {
        const svc::CutResult result = svc::cutFragment(request, m_cancelSaving, progress);

        QMetaObject::invokeMethod(
            this, [=, this] { finishCut(result, targetPath); }, Qt::QueuedConnection);
    });
}

void AppController::exportAudio() {
    if (!canExportAudio()) {
        return;
    }

    // At the first keyframe and at the end of the video the audio goes on to the ends of the file (F-35).
    const bool fromFileStart = svc::sameTime(m_markers.start, m_video.firstKeyframe);
    const bool toFileEnd = svc::sameTime(m_markers.end, m_video.end);
    // The frame in the window becomes the picture of the files (F-39); after a step it is that of the keyframe.
    const svc::AudioExportRequest request{m_videoPath,
                                          fromFileStart ? std::nullopt : std::optional<double>(m_markers.start),
                                          toFileEnd ? std::nullopt : std::optional<double>(m_markers.end),
                                          m_steppedTo.value_or(m_player->position())};

    startSaving();

    m_pool.start([this, request, progress = progressReporter()] {
        const svc::AudioExportResult result = svc::exportAudio(request, m_cancelSaving, progress);

        QMetaObject::invokeMethod(
            this, [=, this] { finishAudioExport(result); }, Qt::QueuedConnection);
    });
}

void AppController::cancelSaving() {
    m_cancelSaving = true;
}

void AppController::startSaving() {
    m_cancelSaving = false;
    m_saving = true;
    setSaveProgress(0);
    setMessage({}, false);
    emit savingChanged();
    emit canSaveChanged();
}

void AppController::stopSaving() {
    m_saving = false;
    emit savingChanged();
    emit canSaveChanged();
}

std::function<void(int)> AppController::progressReporter() {
    return [this](int percent) {
        QMetaObject::invokeMethod(
            this, [this, percent] { setSaveProgress(percent); }, Qt::QueuedConnection);
    };
}

void AppController::finishCut(const svc::CutResult &result, const QString &targetPath) {
    stopSaving();

    switch (result.outcome) {
    case svc::CutOutcome::Done:
        setMessage(tr("Saved %1").arg(QFileInfo(targetPath).fileName()), false);
        openFile(targetPath);

        break;
    case svc::CutOutcome::Cancelled:
        break;
    case svc::CutOutcome::Failed:
        setMessage(result.error, true);

        break;
    }
}

void AppController::finishAudioExport(const svc::AudioExportResult &result) {
    stopSaving();

    switch (result.outcome) {
    case svc::CutOutcome::Done: {
        QStringList names;

        for (const QString &path : result.paths) {
            names.append(QFileInfo(path).fileName());
        }

        setMessage(tr("Saved %1").arg(names.join(QStringLiteral(", "))), false);

        break;
    }
    case svc::CutOutcome::Cancelled:
        break;
    case svc::CutOutcome::Failed:
        setMessage(result.error, true);

        break;
    }
}

void AppController::setSaveProgress(int percent) {
    m_saveProgress = percent;
    emit saveProgressChanged();
}

void AppController::setMessage(const QString &message, bool isError) {
    m_message = message;
    m_messageIsError = isError;
    emit messageChanged();
}

double AppController::previewTime(double seconds) const {
    return svc::framePreviewTime(m_keyframes, m_video.end, seconds);
}

QString AppController::formatTime(double seconds) {
    return svc::formatTime(seconds);
}

int AppController::physicalKey(int key) {
    return svc::physicalKey(key);
}
