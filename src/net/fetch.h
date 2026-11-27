#pragma once
#include <QString>
#include <QUrl>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

// A file that is being downloaded and can be read while it grows: the player decodes a track
// from the stream cache as it arrives, and a finished download is just the same file.
//
// The download runs on a thread of its own, into <path>.part; when the last byte is there the
// file is renamed to <path>. A broken connection is resumed with a Range request.
class Fetch
{
public:
    static std::shared_ptr<Fetch> start(const QUrl &url, const QString &path);
    ~Fetch();

    // Blocks until `size` bytes at `offset` are there (or the file ends). Returns the bytes
    // read, 0 at the end of the file, -1 when the download failed or `abort` was raised.
    int read(qint64 offset, char *buffer, int size, const std::atomic<bool> *abort);
    // Blocks until the download ended; true when the complete file is in place.
    bool wait(const std::atomic<bool> *abort = nullptr);
    // Stops the download and drops the partial file.
    void cancel();

    qint64 total() const { return m_total.load(); }   // -1 while unknown
    qint64 have() const { return m_have.load(); }
    bool done() const { return m_done.load(); }
    bool failed() const { return m_failed.load(); }
    QString error() const;
    QString path() const { return m_path; }

private:
    Fetch(const QUrl &url, const QString &path);
    void run();
    QUrl m_url;
    QString m_path;
    std::thread m_thread;
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    std::atomic<qint64> m_total{-1}, m_have{0};
    std::atomic<bool> m_done{false}, m_failed{false}, m_cancel{false};
    QString m_error;
    int m_fd = -1;   // read side
};
