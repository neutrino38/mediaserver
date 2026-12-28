/**
 * test_filedescriptors.cpp — à court de descripteurs, le mediaserver refuse les
 * nouveaux appels et continue de servir.
 */
#include <gtest/gtest.h>

#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>

#include <chrono>
#include <future>
#include <thread>
#include <vector>

#include "filedescriptors.h"
#include "rtpsession.h"
#include "speech_test_util.h"
#include "xmlrpcserver.h"
#include "../src/jsr309/MediaSession.h"

namespace
{

// Abaisse la limite souple, et prend tous les descripteurs sur demande.
class Shortage
{
public:
	explicit Shortage(unsigned long spare)
	{
		getrlimit(RLIMIT_NOFILE, &saved);
		rlimit low = saved;
		low.rlim_cur = FileDescriptors::InUse() + spare;
		setrlimit(RLIMIT_NOFILE, &low);
	}
	~Shortage()
	{
		Free();
		setrlimit(RLIMIT_NOFILE, &saved);
	}
	void TakeAll()
	{
		for (int fd = dup(0); fd >= 0; fd = dup(0))
			taken.push_back(fd);
	}
	void FreeOne()
	{
		close(taken.back());
		taken.pop_back();
	}
	void Free()
	{
		for (int fd : taken)
			close(fd);
		taken.clear();
	}

private:
	rlimit saved;
	std::vector<int> taken;
};

class PongHandler : public Handler
{
public:
	int ProcessRequest(TRequestInfo*, TSession* const ses) override
	{
		return XmlRpcServer::SendResponse(ses, 200, "pong", 4);
	}
};

int Ping(int port)
{
	return speechtest::Http("127.0.0.1", port, "GET", "/ping").status;
}

}

TEST(FileDescriptors, LaReserveNePrendPasPlusDeLaMoitie)
{
	EXPECT_EQ(109u, FileDescriptors::FitReserve(109, 1024));
	EXPECT_EQ(512u, FileDescriptors::FitReserve(12352, 1024));
}

TEST(FileDescriptors, UnEndpointEstRefusePuisAccepteQuandDesDescripteursSeLiberent)
{
	auto session = std::make_shared<MediaSession>(L"shortage");
	session->Init();
	{
		// Moins que la réserve : refusé alors qu'il en reste.
		Shortage shortage(20);
		const unsigned long before = FileDescriptors::InUse();
		EXPECT_LT(session->EndpointCreate(L"refused", true, true, true, false), 0);
		EXPECT_EQ(before, FileDescriptors::InUse());
	}
	const int id = session->EndpointCreate(L"accepted", true, true, true, false);
	EXPECT_GT(id, 0);
	session->EndpointDelete(id);
	session->End();
}

TEST(FileDescriptors, UneSessionRtpSansSocketEchoueSansFuite)
{
	RTPSession session(MediaFrame::Audio, NULL);
	const unsigned long before = FileDescriptors::InUse();
	{
		// Le RTP s'ouvre, le RTCP non.
		Shortage shortage(8);
		shortage.TakeAll();
		shortage.FreeOne();
		EXPECT_EQ(0, session.Init());
	}
	EXPECT_EQ(before, FileDescriptors::InUse());
}

TEST(FileDescriptors, DesEndpointsSuccessifsNeLaissentRien)
{
	auto session = std::make_shared<MediaSession>(L"wear");
	session->Init();
	session->EndpointDelete(session->EndpointCreate(L"first", true, true, true, false));
	const unsigned long before = FileDescriptors::InUse();
	for (int i = 0; i < 200; ++i)
		session->EndpointDelete(session->EndpointCreate(L"next", true, true, true, i % 2));
	EXPECT_EQ(before, FileDescriptors::InUse());
	session->End();
}

TEST(FileDescriptors, LApiReprendQuandDesDescripteursSeLiberent)
{
	const int port = speechtest::FreePort();
	PongHandler pong;
	XmlRpcServer server(IPAddress::Parse("127.0.0.1").To(port));
	server.AddHandler("/ping", &pong);
	std::atomic<bool> returned{false};
	std::thread thread([&] { server.Start(); returned = true; });
	ASSERT_EQ(200, Ping(port));

	{
		Shortage shortage(8);
		// Le client a sa socket ; accept() n'a plus rien pour la sienne.
		const int client = socket(AF_INET, SOCK_STREAM, 0);
		shortage.TakeAll();
		sockaddr_in to = {};
		to.sin_family = AF_INET;
		to.sin_port = htons(port);
		to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		EXPECT_EQ(0, connect(client, (sockaddr*)&to, sizeof(to)));
		std::this_thread::sleep_for(std::chrono::milliseconds(700));
		EXPECT_FALSE(returned);
		close(client);
	}
	EXPECT_EQ(200, Ping(port));
	EXPECT_FALSE(returned);
	server.Stop();
	thread.join();
}
