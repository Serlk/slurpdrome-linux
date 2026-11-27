#include "fetch.h"
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <chrono>
#include <fcntl.h>
#include <unistd.h>

std::shared_ptr<Fetch> Fetch::start(const QUrl &url, const QString &path)
{
    std::shared_ptr<Fetch> f(new Fetch(url, path));
    f->m_thread = std::thread([raw = f.get()] { raw->run(); });
    return f;
}

Fetch::Fetch(const QUrl &url, const QString &path) : m_url(url), m_path(path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QByteArray part = QFile::encodeName(path + QStringLiteral(".part"));
    // create it now so that readers can open it at once
    const int w = ::open(part.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (w >= 0)
        ::close(w);
    m_fd = ::open(part.constData(), O_RDONLY | O_CLOEXEC);
}

Fetch::~Fetch()
{
    m_cancel.store(!m_done.load());
    m_changed.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    if (m_fd >= 0)
        ::close(m_fd);
    if (!m_done.load())
        QFile::remove(m_path + QStringLiteral(".part"));
}

QString Fetch::error() const
{
    std::lock_guard lk(m_mutex);
    return m_error;
}

void Fetch::cancel()
{
    m_cancel.store(true);
    m_changed.notify_all();
}

int Fetch::read(qint64 offset, char *buffer, int size, const std::atomic<bool> *abort)
{
    {
        std::unique_lock lk(m_mutex);
        while (offset >= m_have.load() && !m_done.load() && !m_failed.load()) {
            if ((abort && abort->load()) || m_cancel.load())
                return -1;
            m_changed.wait_for(lk, std::chrono::milliseconds(100));
        }
    }
    const qint64 have = m_have.load();
    if (offset >= have)
        return m_done.load() ? 0 : -1;
    const ssize_t n = ::pread(m_fd, buffer, size_t(qMin<qint64>(size, have - offset)), offset);
    return n < 0 ? -1 : int(n);
}

bool Fetch::wait(const std::atomic<bool> *abort)
{
    std::unique_lock lk(m_mutex);
    while (!m_done.load() && !m_failed.load()) {
        if (abort && abort->load())
            return false;
        m_changed.wait_for(lk, std::chrono::milliseconds(100));
    }
    return m_done.load();
}

void Fetch::run()
{
    QFile out(m_path + QStringLiteral(".part"));
    QString error;
    bool ok = false;
    if (!out.open(QIODevice::WriteOnly | QIODevice::Append)) {
        error = out.errorString();
    } else {
        // every attempt continues where the previous one stopped
        for (int attempt = 0; attempt < 4 && !ok && !m_cancel.load(); ++attempt) {
            QNetworkAccessManager nam;
            QNetworkRequest req(m_url);
            req.setTransferTimeout(30000);   // of silence, not of the whole transfer
            req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            const qint64 from = m_have.load();
            if (from > 0)
                req.setRawHeader("Range", "bytes=" + QByteArray::number(from) + "-");
            QNetworkReply *reply = nam.get(req);
            QEventLoop loop;
            bool refused = false;
            auto drain = [&] {
                const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (http >= 400 || (from > 0 && http == 200)) {   // an error page, or the server ignored Range
                    refused = true;
                    reply->abort();
                    return;
                }
                if (m_total.load() < 0) {
                    const qint64 len = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
                    if (len > 0)
                        m_total.store(from + len);
                }
                const QByteArray chunk = reply->readAll();
                if (chunk.isEmpty())
                    return;
                out.write(chunk);
                out.flush();
                {
                    std::lock_guard lk(m_mutex);
                    m_have.store(m_have.load() + chunk.size());
                }
                m_changed.notify_all();
            };
            QObject::connect(reply, &QNetworkReply::readyRead, &loop, drain);
            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            QTimer poll;
            QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
                if (m_cancel.load())
                    reply->abort();
            });
            poll.start(150);
            loop.exec();
            if (!refused && reply->error() == QNetworkReply::NoError)
                drain();
            const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (refused || http >= 400) {
                error = http >= 400 ? QStringLiteral("HTTP %1").arg(http) : QStringLiteral("The server cannot resume the download");
                delete reply;
                break;   // asking again would not help
            }
            if (reply->error() == QNetworkReply::NoError) {
                ok = true;
            } else {
                error = reply->errorString();
                if (!m_cancel.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(600 * (attempt + 1)));
            }
            delete reply;
        }
        out.close();
    }
    if (ok && m_have.load() > 0) {
        QFile::remove(m_path);
        ok = QFile::rename(m_path + QStringLiteral(".part"), m_path);
        if (!ok)
            error = QStringLiteral("Cannot store the file");
    } else if (ok) {
        ok = false;
        error = QStringLiteral("Empty answer");
    }
    {
        std::lock_guard lk(m_mutex);
        m_error = ok ? QString() : (m_cancel.load() ? QStringLiteral("Cancelled") : error);
        if (ok) {
            m_total.store(m_have.load());
            m_done.store(true);
        } else {
            m_failed.store(true);
        }
    }
    if (!ok)
        QFile::remove(m_path + QStringLiteral(".part"));   // nothing useful is left of it
    m_changed.notify_all();
}
