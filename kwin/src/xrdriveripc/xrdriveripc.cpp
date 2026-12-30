#include "xrdriveripc.h"
#include <QJsonDocument>
#include <QFile>
#include <QElapsedTimer>
#include <QDebug>
#include <QCoreApplication>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
struct LocalFd {
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    ~LocalFd() { if (fd >= 0) ::close(fd); }
};
QString runtimeDir()
{
    return qEnvironmentVariable("XDG_RUNTIME_DIR",QStringLiteral("/run/user/")+QString::number(getuid()));
}
}

XRDriverIPC &XRDriverIPC::instance() {
    static XRDriverIPC transport;
    return transport;
}

// Single newline-delimited message per connection, just like RayNeo's Python
// client. Preserve a complete reply even if the server immediately closes.
QByteArray XRDriverIPC::request(const QString &method, const QJsonObject &data)
{
    const QByteArray path=QFile::encodeName(runtimeDir()+QStringLiteral("/rayneo-desktop/control.sock"));
    sockaddr_un addr{};
    if (!path.startsWith('/') || path.size()>=int(sizeof addr.sun_path)) return {};
    addr.sun_family=AF_UNIX;
    std::memcpy(addr.sun_path,path.constData(),path.size()+1);
    LocalFd sock;
    if (sock.fd<0) return {};
    QElapsedTimer clock;
    clock.start();
    // Bound the compositor wait. GUI requests can tolerate a longer delay.
    const int limit=QCoreApplication::applicationName().startsWith(QStringLiteral("kwin")) ? 100 : 600;
    auto wait=[&](short interest) {
        pollfd p{sock.fd,interest,0};
        while (true) {
            const int remaining=limit-int(clock.elapsed());
            if (remaining<=0) return false;
            const int n=::poll(&p,1,remaining);
            if (n<0 && errno==EINTR) continue;
            return n>0 && (p.revents & (interest|POLLHUP));
        }
    };
    if (::connect(sock.fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr)<0) {
        if (errno!=EINPROGRESS || !wait(POLLOUT)) return {};
        int e=0;
        socklen_t len=sizeof e;
        if (::getsockopt(sock.fd,SOL_SOCKET,SO_ERROR,&e,&len)!=0 || e!=0) return {};
    }
    ucred peer{};
    socklen_t plen=sizeof peer;
    if (::getsockopt(sock.fd,SOL_SOCKET,SO_PEERCRED,&peer,&plen)!=0 || peer.uid!=getuid()) return {};
    const QJsonObject msg{{QStringLiteral("method"),method},{QStringLiteral("data"),data}};
    const QByteArray out=QJsonDocument(msg).toJson(QJsonDocument::Compact)+'\n';
    qsizetype pos=0;
    while (pos<out.size()) {
        const auto n=::send(sock.fd,out.constData()+pos,out.size()-pos,MSG_NOSIGNAL);
        if (n>0) {pos+=n;continue;}
        if (n<0 && errno==EINTR) continue;
        if (n<0 && errno==EAGAIN && wait(POLLOUT)) continue;
        return {};
    }
    QByteArray in;
    char part[4096];
    while (in.size()<16384) {
        const auto n=::recv(sock.fd,part,sizeof part,0);
        if (n>0) {
            in.append(part,n);
            const auto nl=in.indexOf('\n');
            if (nl>=0 && nl<16384) return in.left(nl).trimmed();
            continue;
        }
        if (n<0 && errno==EINTR) continue;
        if (n<0 && errno==EAGAIN && wait(POLLIN)) continue;
        break;
    }
    return {};
}
static std::optional<QJsonObject> decode(const QByteArray &raw) {
    const auto doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject()) return std::nullopt;
    return doc.object();
}
std::optional<QJsonObject> XRDriverIPC::retrieveConfig() {return decode(request(QStringLiteral("retrieve_config")));}
std::optional<QJsonObject> XRDriverIPC::retrieveDriverState() {return decode(request(QStringLiteral("retrieve_driver_state")));}
bool XRDriverIPC::writeConfig(const QJsonObject &cfg) {return request(QStringLiteral("write_config"),cfg)=="true";}
bool XRDriverIPC::writeControlFlags(const QJsonObject &flags) {return request(QStringLiteral("write_control_flags"),flags)=="true";}
bool XRDriverIPC::resetDriver() {return request(QStringLiteral("reset_driver"))=="true";}
