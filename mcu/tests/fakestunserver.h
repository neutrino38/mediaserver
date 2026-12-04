#ifndef FAKESTUNSERVER_H
#define FAKESTUNSERVER_H

#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <thread>

#include "ipaddress.h"
#include "medkit/stunmessage.h"

// STUN server on `on` (127.0.0.1 by default): answers any Binding Request with a
// Binding Response carrying XOR-MAPPED-ADDRESS. It can lie: `portOffset` shifts
// the mapped port (a NAT translating ports), SeeAs() replaces the mapped
// address (a NAT announcing another public address).
class FakeStunServer
{
public:
	explicit FakeStunServer(int portOffset = 0, const IPAddress& on = IPAddress::Parse("127.0.0.1")) : offset(portOffset), on(on) {}

	bool Start()
	{
		fd = socket(on.Family(), SOCK_DGRAM, 0);
		if (fd < 0)
			return false;

		const IPEndpoint local = on.To(0);
		if (bind(fd, local, local.Len()) != 0)
			return false;

		IPEndpoint bound;
		if (getsockname(fd, bound.Data(), bound.LenPtr()) != 0)
			return false;

		port    = bound.Port();
		running = true;
		worker  = std::thread(&FakeStunServer::Run, this);
		return true;
	}

	~FakeStunServer()
	{
		running = false;
		if (fd >= 0)
			shutdown(fd, SHUT_RDWR);
		if (worker.joinable())
			worker.join();
		if (fd >= 0)
			close(fd);
	}

	// Before Start().
	void SeeAs(const IPAddress& address) { seenAs = address; }

	WORD Port() const { return port; }
	int  Served() const { return served.load(); }
	IPEndpoint Endpoint() const { return on.To(port); }

private:
	void Run()
	{
		while (running)
		{
			pollfd pfd;
			pfd.fd      = fd;
			pfd.events  = POLLIN;
			pfd.revents = 0;

			if (poll(&pfd, 1, 50) <= 0)
				continue;

			BYTE       buffer[1500];
			IPEndpoint from;

			const ssize_t size = recvfrom(fd, buffer, sizeof(buffer), 0, from.Data(), from.LenPtr());
			if (size <= 0)
				continue;

			STUNMessage* req = STUNMessage::Parse(buffer, size);
			if (!req)
				continue;

			const IPEndpoint mapped = (seenAs.IsSet() ? seenAs : from.Address()).To((WORD)(from.Port() + offset));

			STUNMessage* resp = req->CreateResponse();
			resp->AddXorAddressAttribute(mapped.Sockaddr());

			BYTE  out[1500];
			DWORD outLen = resp->NonAuthenticatedFingerPrint(out, sizeof(out));

			//Counted BEFORE sending: the client may otherwise read the counter
			//before this thread increments it.
			++served;
			sendto(fd, out, outLen, 0, from, from.Len());
			delete resp;
			delete req;
		}
	}

	int               fd      = -1;
	WORD              port    = 0;
	int               offset  = 0;
	IPAddress         on;
	IPAddress         seenAs;
	std::atomic<bool> running{false};
	std::atomic<int>  served{0};
	std::thread       worker;
};

#endif
