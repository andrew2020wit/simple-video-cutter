#pragma once

#include <QString>

#include <atomic>
#include <cstdint>
#include <vector>

struct AVFormatContext;
struct AVPacket;
struct AVStream;

namespace svc {

// A file written by a cut or an audio export. The data goes to a temporary file next to the target, which gets the
// target's name only when the file is complete (F-18, F-38); until then the destructor removes the temporary file. The
// methods return an error message for the user, empty on success.
class OutputFile {
public:
    OutputFile(QString targetPath, const std::atomic_bool &cancel);
    ~OutputFile();

    OutputFile(const OutputFile &) = delete;
    OutputFile &operator=(const OutputFile &) = delete;

    const QString &targetPath() const;
    AVFormatContext *context() const;

    // Creates the muxer of the format.
    QString create(const char *muxer);
    // A stream with the codec parameters, the side data, the metadata and the disposition of an input stream. Null
    // without memory.
    AVStream *addStream(const AVStream *from);
    // Creates the temporary file and writes the header.
    QString open();
    // Writes a packet of an input stream to an output stream, with its times moved back by the shift.
    QString write(AVPacket *packet, const AVStream *from, int to, std::int64_t shiftInMicroseconds);
    // Writes the trailer and closes the temporary file.
    QString close();
    // Gives the closed temporary file the name of the target, which must not exist.
    QString rename();

private:
    void fillInAudioDuration(AVPacket *packet, const AVStream *from, const AVStream *to) const;
    void keepDecodingTimesGrowing(AVPacket *packet, const AVStream *to);

    QString m_targetPath;
    QString m_temporaryPath;
    const std::atomic_bool &m_cancel;
    AVFormatContext *m_context = nullptr;
    // By output stream.
    std::vector<std::int64_t> m_lastDecodingTimes;
    bool m_renamed = false;
};

} // namespace svc
