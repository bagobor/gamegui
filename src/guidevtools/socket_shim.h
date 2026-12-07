#pragma once

// The few socket calls that differ between Winsock and POSIX. Private to
// guidevtools: its WebSocket server and that server's test use it.

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#endif

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <string>
#include <system_error>

namespace gui::devtools::net
{
#ifdef _WIN32
	using Socket = SOCKET;
	using PollFd = WSAPOLLFD;
	inline const Socket kNoSocket = INVALID_SOCKET;

	/// Winsock needs it before the first socket; pair with cleanup().
	inline bool startup()
	{
		WSADATA wsa;
		return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
	}

	inline void cleanup()
	{
		WSACleanup();
	}

	inline int pollSockets(PollFd* fds, size_t count, int timeoutMs)
	{
		return WSAPoll(fds, static_cast<ULONG>(count), timeoutMs);
	}

	inline void closeSocket(Socket s)
	{
		closesocket(s);
	}

	inline int lastError()
	{
		return WSAGetLastError();
	}

	/// The call would block, or a signal broke it: try again later.
	inline bool transient(int error)
	{
		return error == WSAEWOULDBLOCK || error == WSAEINTR;
	}

	inline bool setNonBlocking(Socket s)
	{
		u_long on = 1;
		return ioctlsocket(s, static_cast<long>(FIONBIO), &on) == 0;
	}

	/// Bytes sent, or -1 with lastError() set.
	inline long long sendSome(Socket s, const char* data, size_t size)
	{
		return ::send(s, data, static_cast<int>(std::min<size_t>(size, INT_MAX)), 0);
	}

	/// Bytes read, 0 at the end of the stream, or -1 with lastError() set.
	inline long long recvSome(Socket s, char* data, size_t size)
	{
		return ::recv(s, data, static_cast<int>(std::min<size_t>(size, INT_MAX)), 0);
	}

	inline void shutdownWrite(Socket s)
	{
		shutdown(s, SD_SEND);
	}

	inline bool setOption(Socket s, int level, int name, int value)
	{
		return setsockopt(s, level, name, reinterpret_cast<const char*>(&value), static_cast<int>(sizeof(value))) == 0;
	}

	/// Winsock's SO_REUSEADDR would let another socket take the port;
	/// SO_EXCLUSIVEADDRUSE keeps it ours.
	inline void reuseListenAddress(Socket s)
	{
		setOption(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
	}

	/// Blocking reads and writes on s give up after ms milliseconds.
	inline void setTimeouts(Socket s, int ms)
	{
		const DWORD value = static_cast<DWORD>(ms);
		setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&value), static_cast<int>(sizeof(value)));
		setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&value), static_cast<int>(sizeof(value)));
	}

	/// Windows raises no signal on a write to a closed connection.
	inline void noSigPipe(Socket)
	{
	}
#else
	using Socket = int;
	using PollFd = pollfd;
	inline const Socket kNoSocket = -1;

	inline bool startup()
	{
		return true;
	}

	inline void cleanup()
	{
	}

	inline int pollSockets(PollFd* fds, size_t count, int timeoutMs)
	{
		return ::poll(fds, static_cast<nfds_t>(count), timeoutMs);
	}

	inline void closeSocket(Socket s)
	{
		::close(s);
	}

	inline int lastError()
	{
		return errno;
	}

	/// The call would block, or a signal broke it: try again later.
	inline bool transient(int error)
	{
#if EAGAIN != EWOULDBLOCK
		if (error == EWOULDBLOCK)
			return true;
#endif
		return error == EAGAIN || error == EINTR;
	}

	inline bool setNonBlocking(Socket s)
	{
		const int flags = fcntl(s, F_GETFL, 0);
		return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
	}

	// A write to a peer that went away fails with EPIPE instead of raising
	// SIGPIPE, which would end the host: MSG_NOSIGNAL on Linux, the
	// SO_NOSIGPIPE socket option (noSigPipe) on Apple platforms.
#if defined(MSG_NOSIGNAL)
	inline const int kSendFlags = MSG_NOSIGNAL;
#else
	inline const int kSendFlags = 0;
#endif

	/// Bytes sent, or -1 with lastError() set.
	inline long long sendSome(Socket s, const char* data, size_t size)
	{
		return ::send(s, data, size, kSendFlags);
	}

	/// Bytes read, 0 at the end of the stream, or -1 with lastError() set.
	inline long long recvSome(Socket s, char* data, size_t size)
	{
		return ::recv(s, data, size, 0);
	}

	inline void shutdownWrite(Socket s)
	{
		shutdown(s, SHUT_WR);
	}

	inline bool setOption(Socket s, int level, int name, int value)
	{
		return setsockopt(s, level, name, &value, static_cast<socklen_t>(sizeof(value))) == 0;
	}

	/// Listen again at once on a port whose old connections linger.
	inline void reuseListenAddress(Socket s)
	{
		setOption(s, SOL_SOCKET, SO_REUSEADDR, 1);
	}

	/// Blocking reads and writes on s give up after ms milliseconds.
	inline void setTimeouts(Socket s, int ms)
	{
		timeval value{};
		value.tv_sec = ms / 1000;
		value.tv_usec = (ms % 1000) * 1000;
		setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &value, static_cast<socklen_t>(sizeof(value)));
		setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &value, static_cast<socklen_t>(sizeof(value)));
	}

	/// Where MSG_NOSIGNAL does not exist, the socket itself must not raise
	/// SIGPIPE.
	inline void noSigPipe(Socket s)
	{
#if defined(SO_NOSIGPIPE)
		setOption(s, SOL_SOCKET, SO_NOSIGPIPE, 1);
#else
		static_cast<void>(s);
#endif
	}
#endif

	inline std::string errorText(int error)
	{
		return std::system_category().message(error);
	}

	/// 127.0.0.1:port
	inline sockaddr_in loopback(int port)
	{
		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(static_cast<uint16_t>(port));
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		return addr;
	}
}
