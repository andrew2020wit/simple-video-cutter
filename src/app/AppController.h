#pragma once

#include "AudioExporter.h"
#include "FragmentCutter.h"
#include "KeyframeFinder.h"
#include "Markers.h"
#include "MpvObject.h"

#include <QList>
#include <QObject>
#include <QQmlEngine>
#include <QRectF>
#include <QString>
#include <QThreadPool>
#include <QUrl>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// The application state for QML: the open video, the markers, the cut and the audio export. Keyframes are searched in
// the background one request at a time, so that seeking through a slow disk does not stop the window.
class AppController : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(App)
    QML_SINGLETON

    Q_PROPERTY(MpvObject *player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(QString videoName READ videoName NOTIFY readyChanged)
    Q_PROPERTY(double startMarker READ startMarker NOTIFY markersChanged)
    Q_PROPERTY(double endMarker READ endMarker NOTIFY markersChanged)
    Q_PROPERTY(QList<double> keyframes READ keyframes NOTIFY keyframesChanged)
    // The mode in which the mouse selects an area of the picture; leaving it removes the area (F-40).
    Q_PROPERTY(bool selectingArea READ selectingArea WRITE setSelectingArea NOTIFY areaChanged)
    // In fractions of the picture as it is shown; empty: no area, the whole picture is saved.
    Q_PROPERTY(QRectF area READ area NOTIFY areaChanged)
    Q_PROPERTY(bool canCut READ canCut NOTIFY canSaveChanged)
    Q_PROPERTY(bool canExportAudio READ canExportAudio NOTIFY canSaveChanged)
    // A cut or an audio export is running.
    Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)
    Q_PROPERTY(int saveProgress READ saveProgress NOTIFY saveProgressChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY messageChanged)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    MpvObject *player() const;
    void setPlayer(MpvObject *player);
    bool ready() const;
    QString videoName() const;
    // The file being opened or open; empty when there is none.
    QString videoPath() const;
    double startMarker() const;
    double endMarker() const;
    QList<double> keyframes() const;
    bool selectingArea() const;
    void setSelectingArea(bool selecting);
    QRectF area() const;
    bool canCut() const;
    bool canExportAudio() const;
    bool saving() const;
    int saveProgress() const;
    QString message() const;
    bool messageIsError() const;

    // Opens the file given on the command line, or asks for one (F-01).
    void start(const QString &path);

    Q_INVOKABLE void openUrl(const QUrl &url);
    Q_INVOKABLE void seekTo(double seconds);
    Q_INVOKABLE void scrubTo(double seconds);
    // Previous (-1) or next (1) keyframe (F-08).
    Q_INVOKABLE void stepKeyframe(int direction);
    Q_INVOKABLE void setStart();
    Q_INVOKABLE void setEnd();
    // Replaces the area; one that is too small is ignored.
    Q_INVOKABLE void selectArea(const QRectF &area);
    Q_INVOKABLE void playFragment();
    Q_INVOKABLE void cut();
    Q_INVOKABLE void exportAudio();
    Q_INVOKABLE void cancelSaving();
    // The time of the picture over the timeline for the time under the mouse (F-32).
    Q_INVOKABLE double previewTime(double seconds) const;
    Q_INVOKABLE static QString formatTime(double seconds);
    Q_INVOKABLE static int physicalKey(int key);

signals:
    void playerChanged();
    void readyChanged();
    void markersChanged();
    void keyframesChanged();
    void areaChanged();
    void canSaveChanged();
    void savingChanged();
    void saveProgressChanged();
    void messageChanged();
    // A file has to be chosen with the open file dialog.
    void fileRequested();
    // The file cannot be opened; the file is requested again after the message.
    void openFailed(const QString &message);

private:
    enum class LookupKind {
        SetStart,
        SetEnd,
        PreviousKeyframe,
        NextKeyframe,
    };

    struct Lookup {
        LookupKind kind;
        double position;
    };

    struct LookupResult {
        svc::Markers markers;
        // A search for the keyframe of a step, and not for a marker.
        bool isStep;
        std::optional<double> seekTarget;
    };

    enum class FragmentPlayback {
        Off,
        Seeking,
        Playing,
    };

    void openFile(const QString &path);
    void finishOpening(int generation, const QString &path, const std::shared_ptr<svc::KeyframeFinder> &finder,
                       double firstKeyframe, const QString &error);
    void handleFileLoaded();
    void startKeyframeScan();
    void stopKeyframeScan();
    void addKeyframes(int generation, const std::vector<double> &keyframes);
    void failOpening(const QString &error);
    void enqueueLookup(LookupKind kind);
    void runNextLookup();
    void finishLookup(int generation, const LookupResult &result);
    void handleSeekCompleted();
    void handlePositionChanged();
    void handlePausedChanged();
    bool canSave() const;
    void startSaving();
    void stopSaving();
    void finishCut(const svc::CutResult &result, const QString &targetPath);
    void finishAudioExport(const svc::AudioExportResult &result);
    void setSaveProgress(int percent);
    // Progress of the task that runs in the background, reported in the window's thread.
    std::function<void(int)> progressReporter();
    void setMessage(const QString &message, bool isError);

    MpvObject *m_player = nullptr;
    QString m_videoPath;
    bool m_ready = false;
    double m_firstKeyframe = 0;
    int m_audioTrackCount = 0;
    svc::VideoRange m_video;
    svc::Markers m_markers;
    bool m_selectingArea = false;
    QRectF m_area;
    // Used by one background task at a time.
    std::shared_ptr<svc::KeyframeFinder> m_finder;
    // Opening a file makes results of older requests obsolete.
    int m_generation = 0;
    std::deque<Lookup> m_lookups;
    bool m_lookupRunning = false;
    // A key that repeats does not pile up seeks: the next step starts when the last one has finished.
    bool m_stepPending = false;
    // The keyframe the last step went to, while the video stays there. mpv can show its picture at a slightly later
    // time (the time line of Ogg differs a little, the packet times of MPEG-PS can be off by a few frames), and a step
    // back from that time would find the same keyframe.
    std::optional<double> m_steppedTo;
    FragmentPlayback m_fragmentPlayback = FragmentPlayback::Off;
    bool m_saving = false;
    int m_saveProgress = 0;
    std::atomic_bool m_cancelSaving = false;
    // The list grows while the file is scanned. Each scan has its flag, as the next one can start before it ends.
    QList<double> m_keyframes;
    std::shared_ptr<std::atomic_bool> m_cancelScan;
    QString m_message;
    bool m_messageIsError = false;
    // Last member: its destructor waits for the tasks, which use the others.
    QThreadPool m_pool;
};
